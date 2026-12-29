"""Builds Mesa's Turnip, the driver for Adreno chips, for the app:

    python engine/turnip.py            configures once, builds what changed, and puts it into the app

The source and flex/bison come from their official pages, by hand and once:
  engine/build/mesa/src/mesa-26.3.3        https://archive.mesa3d.org/mesa-26.3.3.tar.xz
  engine/build/mesa/tools/flexbison        https://github.com/lexxmark/winflexbison (2.5.26)

It talks to the phone's own kernel driver (KGSL) and has no windows of its own: our Vulkan
library (windows_vulkan.cpp) shows the pictures. So it needs none of X11, Wayland and DRM.
"""
import hashlib, os, pathlib, subprocess, sys

HERE = pathlib.Path(__file__).resolve().parent
BUILD = HERE / "build/mesa"
SOURCE = BUILD / "src/mesa-26.3.3"
SDK = pathlib.Path(os.environ.get("ANDROID_HOME") or pathlib.Path.home() / "AppData/Local/Android/Sdk")
NDK = sorted((SDK / "ndk").iterdir())[-1] / "toolchains/llvm/prebuilt/windows-x86_64"
MESON = HERE / "build/native/meson/meson.py"
OPTIONS = """
    platforms= vulkan-drivers=freedreno gallium-drivers= freedreno-kmds=kgsl
    egl=disabled gbm=disabled glx=disabled opengl=false gles1=disabled gles2=disabled glvnd=disabled
    llvm=disabled zstd=disabled expat=disabled xmlconfig=disabled libunwind=disabled valgrind=disabled
    display-info=disabled spirv-tools=disabled perfetto=false build-tests=false vulkan-layers= tools=
    b_ndebug=true cpp_rtti=false default_library=static
""".split()


TIGHT = """      /* Playcrest: small textures that are only read, see engine/turnip.py. The app says how short their rows may be. */
      static const char *rows = getenv("PLAYCREST_SMALL");
      static const unsigned tight_rows = !rows ? 0 : !strcmp(rows, "64") ? 1 : !strcmp(rows, "256") ? 2 : 0;
      if (tight_rows && image->vk.image_type == VK_IMAGE_TYPE_2D && !plane_layouts && modifier == DRM_FORMAT_MOD_INVALID && tile_mode == TILE6_3 &&
          tu6_plane_count(image->vk.format) == 1 && !params.is_3d && !params.sparse && params.nr_samples == 1 &&
          !util_format_is_depth_or_stencil(format) &&
          !((image->vk.usage | pCreateInfo->usage) & ~(VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) &&
          !vk_find_struct_const(pCreateInfo->pNext, EXTERNAL_MEMORY_IMAGE_CREATE_INFO)) {
         struct fdl_layout tight;

         params.tile_mode = TILE6_LINEAR;
         params.ubwc = false;
         params.tight = tight_rows;
         fdl6_layout_image(&tight, &device->physical_device->dev_info, &params, NULL);
         if (tight.size <= 32768 && tight.size * 2 <= layout->size)
            *layout = tight;
      }

"""


WAYS = """   /* Playcrest: PLAYCREST_OLD names the ways of the original driver to keep, see engine/turnip.py. With PLAYCREST_TRY every
    * second device of a program has those of its letters, so that a test compares both ways while the chip's clock is the same.
    */
   static uint32_t playcrest_devices;
   const char *old_ways = getenv("PLAYCREST_OLD"), *try_ways = getenv("PLAYCREST_TRY"), *tuning = getenv("TU_AUTOTUNE_ALGO");
   const uint32_t number = p_atomic_inc_return(&playcrest_devices);
   const auto old_way = [&](char letter) {
      return (old_ways && strchr(old_ways, letter)) || (try_ways && number % 2 == 0 && strchr(try_ways, letter));
   };
   device->old_memory = old_way('m');
   device->old_steps = old_way('s');
   device->old_wide = old_way('w');
   device->old_heavy = old_way('x');
   device->old_draws = old_way('d') || !tuning || strcmp(tuning, "prefer_sysmem") || getenv("TU_AUTOTUNE_FLAGS");
   if (try_ways && *try_ways)
      fprintf(stderr, "Playcrest: device %u old memory %d wide %d heavy %d steps %d draws %d\\n", number, device->old_memory, device->old_wide, device->old_heavy, device->old_steps, device->old_draws);

"""


WIDE = """/* Playcrest: calculation shaders that work on 128 points at a time, see engine/turnip.py. Whether the groups of a shader know
 * nothing of each other or of their own members: then it cannot tell whether two of them are calculated together.
 */
static bool
tu_can_widen(const nir_shader *nir)
{
   const struct shader_info *info = &nir->info;
   const unsigned points = info->workgroup_size[0] * info->workgroup_size[1] * info->workgroup_size[2];
   if (info->workgroup_size_variable || info->shared_size || info->derivative_group != DERIVATIVE_GROUP_NONE ||
       points > 64 || !util_is_power_of_two_nonzero(points) || !util_is_power_of_two_nonzero(info->workgroup_size[0]))
      return false;

   nir_foreach_function_impl(impl, nir) {
      nir_foreach_block(block, impl) {
         nir_foreach_instr(instr, block) {
            if (instr->type == nir_instr_type_call)
               return false;
            if (instr->type == nir_instr_type_tex && nir_tex_instr_has_implicit_derivative(nir_instr_as_tex(instr)))
               return false;
            if (instr->type != nir_instr_type_intrinsic)
               continue;
            nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
            switch (intr->intrinsic) {
            case nir_intrinsic_barrier:
               if (nir_intrinsic_execution_scope(intr) != SCOPE_NONE)
                  return false;
               break;
            case nir_intrinsic_load_workgroup_id:
            case nir_intrinsic_load_local_invocation_id:
            case nir_intrinsic_load_local_invocation_index:
               if (intr->def.bit_size != 32)
                  return false;
               break;
            default:
               for (const char *word : {"subgroup", "ballot", "vote", "reduce", "scan", "quad", "invocation", "shared", "workgroup_size", "ddx", "ddy", "ray"}) {
                  if (strstr(nir_intrinsic_infos[intr->intrinsic].name, word))
                     return false;
               }
            }
         }
      }
   }
   return true;
}

struct tu_widening {
   unsigned size[3]; /* of a group as the program wrote it */
   unsigned times;   /* how many of them the chip takes as one, next to each other in x */
};

static bool
tu_widen_intrinsic(nir_builder *b, nir_intrinsic_instr *intr, void *data)
{
   const struct tu_widening *w = (const struct tu_widening *) data;
   nir_def *now;

   b->cursor = nir_before_instr(&intr->instr);
   switch (intr->intrinsic) {
   case nir_intrinsic_load_local_invocation_id:
   case nir_intrinsic_load_local_invocation_index: {
      nir_def *id = nir_load_local_invocation_id(b);
      nir_def *x = nir_iand_imm(b, nir_channel(b, id, 0), w->size[0] - 1);
      if (intr->intrinsic == nir_intrinsic_load_local_invocation_id)
         now = nir_vec3(b, x, nir_channel(b, id, 1), nir_channel(b, id, 2));
      else
         now = nir_iadd(b, x, nir_iadd(b, nir_imul_imm(b, nir_channel(b, id, 1), w->size[0]),
                                       nir_imul_imm(b, nir_channel(b, id, 2), w->size[0] * w->size[1])));
      break;
   }
   case nir_intrinsic_load_workgroup_id: {
      nir_def *id = nir_load_workgroup_id(b);
      nir_def *part = nir_ushr_imm(b, nir_channel(b, nir_load_local_invocation_id(b), 0), util_logbase2(w->size[0]));
      now = nir_vec3(b, nir_iadd(b, nir_imul_imm(b, nir_channel(b, id, 0), w->times), part), nir_channel(b, id, 1), nir_channel(b, id, 2));
      break;
   }
   default:
      return false;
   }
   nir_def_replace(&intr->def, now);
   return true;
}

nir_shader *
tu_widen_groups(void *mem_ctx, const nir_shader *nir)
{
   if (!tu_can_widen(nir))
      return NULL;

   nir_shader *wide = nir_shader_clone(mem_ctx, nir);
   struct tu_widening w;
   for (unsigned i = 0; i < 3; i++)
      w.size[i] = nir->info.workgroup_size[i];
   w.times = 128 / (w.size[0] * w.size[1] * w.size[2]);
   wide->info.workgroup_size[0] *= w.times;
   NIR_PASS(_, wide, nir_shader_intrinsics_pass, tu_widen_intrinsic, nir_metadata_control_flow, &w);
   return wide;
}

/* The form of a calculation shader to use where the size of the step is known. While one bundle of points waits for a texture, the
 * chip works on another. Mesa's makers found that this needs room for eight of them, but not for this chip and these shaders.
 */
struct tu_shader *
tu_step_form(const struct tu_device *dev, struct tu_shader *shader)
{
   if (!shader->wide || dev->old_wide || (dev->old_heavy && shader->wide->variant->info.max_waves < 8))
      return shader;
   return shader->wide;
}

"""


SETS = """/* Playcrest: the sets of descriptors that are not the ones the chip was last told about, see engine/turnip.py. An address
 * counts only if tu6_emit_descriptor_sets writes it: others can be left over from what the command buffer was used for before.
 */
static uint32_t
tu_changed_sets(struct tu_cmd_buffer *cmd, struct tu_descriptor_state *state, bool all)
{
   const int reserved = state->max_dynamic_offset_size ? cmd->device->physical_device->reserved_set_idx : -1;
   uint32_t changed = 0;
   for (int i = 0; i < MAX_SETS; i++) {
      const uint64_t iova = i < (int) state->max_sets_bound || i == reserved ? state->set_iova[i] : 0;
      changed |= (state->told_iova[i] != iova) << i;
      state->told_iova[i] = iova;
   }
   if (all || !state->told)
      changed = BITFIELD_MASK(MAX_SETS);
   state->told = true;
   return changed;
}

"""


# Small changes to the source, each made once: file, what is there, what comes in its place.
CHANGES = [
    # A check of the style of its own source, which does not know Windows' paths.
    ("src/freedreno/meson.build", "elif check_xml_includes.returncode() != 0", "elif false"),
    # flex runs on Windows here, but its output is for Android.
    ("meson.build", "prog_flex = [prog_flex, '--wincompat']", "prog_flex = [prog_flex]"),
    # Memory that comes from an Android window. No Windows program has any, and apps do not get this function.
    ("src/freedreno/vulkan/tu_device.cc", "#if DETECT_OS_ANDROID\n      const native_handle_t *handle",
     "#if 0\n      const native_handle_t *handle"),
    # Android keeps sync_wait from apps. Mesa has its own, for kernels since 4.7, and Android 11 needs a newer one.
    ("src/util/libsync.h", "#if DETECT_OS_ANDROID\n/* On Android, rely", "#if 0\n/* On Android, rely"),
    # Without a window system the driver says that it cannot show pictures, and leaves out ten more abilities. Ours are shown by
    # windows_vulkan.cpp, but DirectX asks the driver first and refused it (0.8.5). So it says the same as the ready-made one.
    ("src/freedreno/vulkan/tu_wsi.h", "#endif\n\nVkResult\ntu_wsi_init", "#endif\n#undef TU_USE_WSI_PLATFORM\n#define TU_USE_WSI_PLATFORM\n\nVkResult\ntu_wsi_init"),
    ("src/freedreno/vulkan/meson.build", "tu_wsi = false\n\nif with_platform_x11", "tu_wsi = true  # see tu_wsi.h\n\nif with_platform_x11"),
    # Small textures. Tiles need rows of 1024 bytes for most compressed formats, but a row of a texture with 64 x 64 texels has
    # 256 or less, and its smaller levels even less. So it took 36 KB instead of 6, and large games hold more than ten thousand
    # of them. Without tiles the chip reads rows of 64 bytes, according to the names of its registers. Mesa itself goes down to
    # 256 for the largest texels only, in pictures from other programs. So the app tries both ways with a test on every phone
    # (engine/gfxtest64/textures.cpp), and sets PLAYCREST_SMALL to the one that works. Without it nothing changes.
    ("src/freedreno/fdl/freedreno_layout.h", "   bool sparse;\n\n   bool force_disable_linear_fallback;",
     "   bool sparse;\n\n   /* Playcrest: short rows, only for textures that nothing is drawn to. 1: of 64 bytes, 2: of at least 4 texels or blocks. */\n   unsigned tight;\n\n"
     "   bool force_disable_linear_fallback;"),
    ("src/freedreno/fdl/fd6_layout.c", "         if (!explicit_layout)\n            layout->pitchalign = fdl_cpp_shift(layout);",
     "         if (params->tight == 1)\n            layout->pitchalign = 0;\n         else if (!explicit_layout && !params->tight)\n            layout->pitchalign = fdl_cpp_shift(layout);"),
    ("src/freedreno/fdl/fd6_layout.c", "      if (level == params->mip_levels - 1)\n         nblocksy",
     "      if (level == params->mip_levels - 1 && !params->tight)\n         nblocksy"),
    ("src/freedreno/fdl/fd6_layout.c", "      layout->size = layout->layer_size * params->array_size;",
     "      layout->size = params->tight && params->array_size == 1 ? align64(layout->size, 64) : layout->layer_size * params->array_size;"),
    ("src/freedreno/vulkan/tu_image.cc", "      if (TU_DEBUG(LAYOUT))\n         fdl_dump_layout(layout);", TIGHT + "      if (TU_DEBUG(LAYOUT))\n         fdl_dump_layout(layout);"),
    # Which memory is whose. A phone has one memory for everything, and the original driver gives all of it out as memory that
    # the processor can write to as well. Translated programs are slow at that unless the processor caches it, so the app has the
    # driver make it cached and coherent (tu_override_uncached_as_cache_coherent, see Windows.kt). But then the chip has to ask
    # the processor's caches at every access, also for what only the chip ever touches: the pictures it draws, shadows,
    # textures and vertices, which are nearly all of it. Now there is a kind of memory for the chip alone, the first
    # in the list, as graphics cards have it. DirectX, OpenGL and Vulkan programs all choose it by themselves for such things. Only what
    # a program may write or read stays coherent. The driver's own lists of commands are as in the original driver: the
    # processor writes them once and in order, and the chip does not ask for them.
    ("src/freedreno/vulkan/tu_device.cc", "   device->memory.type_count = 1;\n   device->memory.types[0] =\n      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |\n      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |",
     "   device->memory.type_count = 2;\n   device->memory.types[0] = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT; /* Playcrest: for the chip alone */\n   device->memory.types[1] =\n"
     "      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |\n      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |"),
    ("src/freedreno/vulkan/tu_device.cc", "   } else {\n      result = tu_bo_init_new_explicit_iova(\n         device, &mem->vk.base, &mem->bo, size, align,",
     "   } else {\n      /* Playcrest: only memory that a program can write to. tu_knl.cc did it for all. */\n"
     "      const int cached = device->physical_device->preferred_uncached_as_cached_index;\n"
     "      if (cached >= 0 && (mem_property & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) && !(mem_property & VK_MEMORY_PROPERTY_HOST_CACHED_BIT))\n"
     "         mem_property = device->physical_device->memory.types[cached];\n"
     "      result = tu_bo_init_new_explicit_iova(\n         device, &mem->vk.base, &mem->bo, size, align,"),
    ("src/freedreno/vulkan/tu_knl.cc", "   if (dev->physical_device->preferred_uncached_as_cached_index >= 0 &&\n      (mem_property & replace_flags_mask) == replace_flags_match) {",
     "   if (dev->physical_device->preferred_uncached_as_cached_index >= 0 && dev->old_memory &&\n"
     "       ((mem_property & replace_flags_mask) == replace_flags_match || mem_property == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {"),
    # Programs announce what they wrote, also in coherent memory, where there is nothing to do. The driver walked through all of it.
    ("src/freedreno/vulkan/tu_device.cc", "      tu_bo_sync_cache(device, mem->bo, ranges[i].offset, ranges[i].size, op);",
     "      if (mem->bo->cached_non_coherent)\n         tu_bo_sync_cache(device, mem->bo, ranges[i].offset, ranges[i].size, op);"),
    # How many points are calculated together. Each of the chip's cores has 128 calculators for whole numbers of 32 bits, and takes 64 or 128
    # points at a time. Nearly all games write their calculations for groups of 64, because that suits other graphics cards: 8 by 8
    # points of a picture, or 4 by 4 by 4 of a room (289 of 297 shaders of God of War). The chip never puts two groups together, so
    # with those half of it may have nothing to do. God of War's fog took twice as long as its instructions should.
    # Now such a shader is also made for as many neighbouring groups at once as give 128 points, if its groups know nothing of each other: no
    # shared memory, no waiting for each other, no questions about neighbours. It finds out from its place which group it
    # belongs to. The last ones may be fewer, the chip can do that. Steps whose size only the chip knows keep the shader as written.
    ("src/freedreno/vulkan/tu_shader.cc", "void\ntu_lower_nir(struct tu_device *dev,", WIDE + "void\ntu_lower_nir(struct tu_device *dev,"),
    ("src/freedreno/vulkan/tu_shader.cc", "   ir3_blob_write writer { blob };\n   tu_shader_cache_process_blob(writer, shader);\n",
     "   ir3_blob_write writer { blob };\n   tu_shader_cache_process_blob(writer, shader);\n"
     "   writer.boolean(shader->wide != NULL);\n   if (shader->wide)\n      tu_shader_cache_process_blob(writer, shader->wide);\n"),
    ("src/freedreno/vulkan/tu_shader.cc", "   tu_shader_cache_process_blob(reader, shader);\n\n   VkResult result = tu_upload_shader(dev, shader);\n   if (result != VK_SUCCESS) {\n      vk_free(&dev->vk.alloc, shader);\n      return NULL;\n   }\n",
     "   tu_shader_cache_process_blob(reader, shader);\n   bool has_wide = false;\n   reader.boolean(has_wide);\n"
     "   struct tu_shader *wide = has_wide ? tu_shader_init(dev, NULL, 0) : NULL;\n   if (has_wide && !wide)\n      return NULL;\n"
     "   if (wide)\n      tu_shader_cache_process_blob(reader, wide);\n\n"
     "   VkResult result = tu_upload_shader(dev, shader);\n   if (result != VK_SUCCESS) {\n      vk_free(&dev->vk.alloc, shader);\n      return NULL;\n   }\n"
     "   if (wide && tu_upload_shader(dev, wide) == VK_SUCCESS)\n      shader->wide = wide;\n"),
    ("src/freedreno/vulkan/tu_shader.cc", "   vk_free(&dev->vk.alloc, shader);\n}", "   if (shader->wide) {\n      vk_pipeline_cache_object_finish(&shader->wide->base);\n      tu_shader_destroy(dev, shader->wide);\n   }\n\n   vk_free(&dev->vk.alloc, shader);\n}"),
    ("src/freedreno/vulkan/tu_shader.h", "   const struct ir3_shader_variant *safe_const_variant;\n", "   const struct ir3_shader_variant *safe_const_variant;\n   struct tu_shader *wide; /* Playcrest: the same for 128 points at a time, or NULL */\n"),
    ("src/freedreno/vulkan/tu_shader.h", "void\ntu_shader_destroy(struct tu_device *dev,", "nir_shader *\ntu_widen_groups(void *mem_ctx, const nir_shader *nir);\n\nstruct tu_shader *\ntu_step_form(const struct tu_device *dev, struct tu_shader *shader);\n\nvoid\ntu_shader_destroy(struct tu_device *dev,"),
    ("src/freedreno/vulkan/tu_pipeline.cc", "      tu_lower_nir(dev, nir, &key, &ir3_key, &info);\n      result = tu_shader_create(dev, &shader, nir, &key, &info, &ir3_key,\n                                pipeline_blake3, sizeof(pipeline_blake3), layout,\n                                executable_info);\n      if (!shader) {\n         goto fail;\n      }\n",
     "      tu_lower_nir(dev, nir, &key, &ir3_key, &info);\n      nir_shader *wide = CHIP >= A7XX ? tu_widen_groups(pipeline_mem_ctx, nir) : NULL;\n"
     "      result = tu_shader_create(dev, &shader, nir, &key, &info, &ir3_key,\n                                pipeline_blake3, sizeof(pipeline_blake3), layout,\n                                executable_info);\n      if (!shader) {\n         goto fail;\n      }\n"
     "      /* Playcrest: twice the points need twice the registers, and there should be room for two such bundles in each half of a core. */\n"
     "      const struct ir3_info *used = &shader->variant->info;\n"
     "      if (wide && 4 * (used->max_reg + 1 + (used->max_half_reg + 2) / 2) <= (int) dev->compiler->reg_size_vec4) {\n"
     "         struct tu_shader_key wide_key = key;\n         wide_key.real_wavesize = IR3_DOUBLE_ONLY;\n"
     "         struct ir3_shader_key wide_ir3_key = {};\n"
     "         if (tu_shader_create(dev, &shader->wide, wide, &wide_key, &info, &wide_ir3_key, NULL, 0, layout, false) != VK_SUCCESS)\n"
     "            shader->wide = NULL;\n      }\n"),
    ("src/freedreno/vulkan/tu_pipeline.cc", "   tu_append_executable(&pipeline->base, v, nir_initial_disasm);\n\n   pipeline->instrlen",
     "   tu_append_executable(&pipeline->base, v, nir_initial_disasm);\n   if (shader->wide)\n      tu_append_executable(&pipeline->base, shader->wide->variant, NULL);\n\n   pipeline->instrlen"),
    ("src/freedreno/vulkan/tu_cmd_buffer.h", "   struct tu_shader *shaders[MESA_SHADER_STAGES];\n", "   struct tu_shader *shaders[MESA_SHADER_STAGES];\n   const struct tu_shader *told_compute; /* Playcrest: whose state the chip has */\n"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "      tu_cs_emit_state_ib(&cmd->cs,\n                          pipeline->shaders[MESA_SHADER_COMPUTE]->state);\n",
     "      const struct tu_shader *compute = tu_step_form(cmd->device, pipeline->shaders[MESA_SHADER_COMPUTE]);\n"
     "      tu_cs_emit_state_ib(&cmd->cs, compute->state);\n      cmd->state.told_compute = compute;\n"),
    ("src/freedreno/vulkan/tu_acceleration_structure.cc", "      tu_cs_emit_state_ib(&cmd->cs, state->compute_shader->state);\n",
     "      tu_cs_emit_state_ib(&cmd->cs, state->compute_shader->state);\n      cmd->state.told_compute = state->compute_shader;\n"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   struct tu_cs *cs = &cmd->cs;\n   struct tu_shader *shader = cmd->state.shaders[MESA_SHADER_COMPUTE];\n",
     "   struct tu_cs *cs = &cmd->cs;\n   struct tu_shader *const bound = cmd->state.shaders[MESA_SHADER_COMPUTE];\n   struct tu_shader *shader = bound;\n\n"
     "   /* Playcrest: the step counted in points, and the shader that takes 128 of them at a time. */\n"
     "   const struct tu_dispatch_info *const asked = info;\n   struct tu_dispatch_info points;\n"
     "   if (!info->indirect && !info->unaligned && info->blocks[0] > 1 && tu_step_form(cmd->device, shader) != shader) {\n"
     "      points = *info;\n      points.unaligned = true;\n      for (unsigned i = 0; i < 3; i++)\n         points.blocks[i] *= shader->variant->local_size[i];\n"
     "      info = &points;\n      shader = shader->wide;\n   }\n"
     "   if (cmd->state.told_compute != shader) {\n      tu_cs_emit_state_ib(cs, shader->state);\n      cmd->state.told_compute = shader;\n   }\n"
     "   cmd->state.shaders[MESA_SHADER_COMPUTE] = shader;\n"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   tu_emit_compute_driver_params<CHIP>(cmd, cs, info);\n", "   tu_emit_compute_driver_params<CHIP>(cmd, cs, asked);\n"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   cmd->state.total_dispatches++;\n}", "   cmd->state.shaders[MESA_SHADER_COMPUTE] = bound;\n   cmd->state.total_dispatches++;\n}"),
    # What small draws and steps cost. The chip keeps the descriptors of textures and buffers it has read. Whenever a game changed one of
    # its eight sets of them, or only the shader, the driver made it forget all eight. Now it forgets those whose address changed.
    # That holds only if the chip sees every change. In tiles it skips draws that are not visible there, together with what
    # they set, and it may do so with draws that turn out to be empty or are switched off by a condition. So draws keep the old way
    # unless pictures are always drawn directly, and after each draw of that sort.
    ("src/freedreno/vulkan/tu_cmd_buffer.h", "   uint64_t set_iova[MAX_SETS];\n   uint32_t max_sets_bound;",
     "   uint64_t set_iova[MAX_SETS];\n   uint64_t told_iova[MAX_SETS]; /* Playcrest: what the chip was last told, once told is set */\n   bool told;\n   uint32_t max_sets_bound;"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "      cmd_buffer->descriptors[i].max_sets_bound = 0;",
     "      cmd_buffer->descriptors[i].max_sets_bound = 0;\n      cmd_buffer->descriptors[i].told = false;"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "template <chip CHIP>\nstatic void\ntu6_emit_descriptor_sets(struct tu_cmd_buffer *cmd,", SETS + "template <chip CHIP>\nstatic void\ntu6_emit_descriptor_sets(struct tu_cmd_buffer *cmd,"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   struct tu_cs *cs, state_cs;\n\n   if (bind_point == VK_PIPELINE_BIND_POINT_GRAPHICS) {\n      sp_bindless_base_reg",
     "   struct tu_cs *cs, state_cs;\n\n   const bool graphics = bind_point == VK_PIPELINE_BIND_POINT_GRAPHICS;\n"
     "   const bool all = cmd->state.predication_active ||\n"
     "      (graphics ? cmd->device->old_draws || TU_DEBUG(GMEM) || (cmd->state.dirty & TU_CMD_DIRTY_DRAW_STATE) : cmd->device->old_steps);\n"
     "   const uint32_t changed = tu_changed_sets(cmd, descriptors_state, all);\n"
     "   if (!changed)\n      return;\n\n"
     "   if (bind_point == VK_PIPELINE_BIND_POINT_GRAPHICS) {\n      sp_bindless_base_reg"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "      .cs_bindless = bind_point == VK_PIPELINE_BIND_POINT_COMPUTE ? CHIP == A6XX ? 0x1f : 0xff : 0,\n"
     "      .gfx_bindless = bind_point == VK_PIPELINE_BIND_POINT_GRAPHICS ? CHIP == A6XX ? 0x1f : 0xff : 0,\n",
     "      .cs_bindless = bind_point == VK_PIPELINE_BIND_POINT_COMPUTE ? CHIP == A6XX ? 0x1f : changed : 0,\n"
     "      .gfx_bindless = bind_point == VK_PIPELINE_BIND_POINT_GRAPHICS ? CHIP == A6XX ? 0x1f : changed : 0,\n"),
    # A pass starts with everything, and so does what follows a draw that the chip may have skipped.
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   struct tu_render_pass_state *rp = &cmd->state.rp;\n\n   trace_start_draw(",
     "   struct tu_render_pass_state *rp = &cmd->state.rp;\n\n"
     "   if (cmd->state.dirty & TU_CMD_DIRTY_DRAW_STATE)\n      cmd->state.dirty |= TU_CMD_DIRTY_DESC_SETS;\n\n   trace_start_draw("),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   cmd->state.dirty &= TU_CMD_DIRTY_COMPUTE_DESC_SETS;\n   BITSET_ZERO(cmd->vk.dynamic_graphics_state.dirty);\n   return VK_SUCCESS;",
     "   cmd->state.dirty &= TU_CMD_DIRTY_COMPUTE_DESC_SETS;\n   BITSET_ZERO(cmd->vk.dynamic_graphics_state.dirty);\n"
     "   if (!draw_count || cmd->state.predication_active)\n      cmd->descriptors[VK_PIPELINE_BIND_POINT_GRAPHICS].told = false;\n   return VK_SUCCESS;"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   if (!dynamic_draw_state_dirty && !(dirty & ~TU_CMD_DIRTY_COMPUTE_DESC_SETS))\n      return VK_SUCCESS;",
     "   if (!dynamic_draw_state_dirty && !(dirty & ~TU_CMD_DIRTY_COMPUTE_DESC_SETS)) {\n"
     "      if (!draw_count || cmd->state.predication_active)\n         cmd->descriptors[VK_PIPELINE_BIND_POINT_GRAPHICS].told = false;\n      return VK_SUCCESS;\n   }"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   tu6_draw_common<CHIP>(cmd, cs, false, vertexCount);", "   tu6_draw_common<CHIP>(cmd, cs, false, instanceCount ? vertexCount : 0);"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   tu6_draw_common<CHIP>(cmd, cs, true, indexCount);", "   tu6_draw_common<CHIP>(cmd, cs, true, instanceCount ? indexCount : 0);"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "         tu6_draw_common<CHIP>(cmd, cs, false, max_vertex_count);", "         tu6_draw_common<CHIP>(cmd, cs, false, instanceCount ? max_vertex_count : 0);"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "         tu6_draw_common<CHIP>(cmd, cs, true, max_index_count);", "         tu6_draw_common<CHIP>(cmd, cs, true, instanceCount ? max_index_count : 0);"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   uint32_t max_vertex_count = 0;\n   if (has_tess) {", "   uint32_t max_vertex_count = 0;\n   /* Playcrest: always, to know whether there is anything to draw. */ {"),
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   uint32_t max_index_count = 0;\n   if (has_tess) {", "   uint32_t max_index_count = 0;\n   /* Playcrest: always, to know whether there is anything to draw. */ {"),
    # Lists of commands inside of others leave their own descriptors behind.
    ("src/freedreno/vulkan/tu_cmd_buffer.cc", "   assert(commandBufferCount > 0);\n\n   /* Emit any pending flushes. */\n   if (cmd->state.pass) {",
     "   assert(commandBufferCount > 0);\n\n   for (unsigned i = 0; i < MAX_BIND_POINTS; i++)\n      cmd->descriptors[i].told = false;\n   cmd->state.dirty |= TU_CMD_DIRTY_COMPUTE_DESC_SETS | TU_CMD_DIRTY_DESC_SETS;\n\n"
     "   /* Emit any pending flushes. */\n   if (cmd->state.pass) {"),
    # See shaders() below.
    ("src/freedreno/vulkan/tu_device.cc", "#include \"tu_wsi.h\"\n", "#include \"tu_wsi.h\"\n#include \"playcrest.h\"\n"),
    # Each of these has its own old way, for the test on the phone (engine/gfxtest64/pace.cpp) and for phones where it is faster.
    ("src/freedreno/vulkan/tu_device.h", "struct tu_device\n{\n   struct vk_device vk;\n   struct tu_instance *instance;\n",
     "struct tu_device\n{\n   struct vk_device vk;\n   struct tu_instance *instance;\n\n   bool old_memory, old_wide, old_heavy, old_steps, old_draws; /* Playcrest, see tu_device.cc */\n"),
    ("src/freedreno/vulkan/tu_device.cc", "   device->vk.command_buffer_ops = &tu_cmd_buffer_ops;\n", WAYS + "   device->vk.command_buffer_ops = &tu_cmd_buffer_ops;\n"),
]


# Changes in these files do not change what a shader becomes.
NOT_SHADERS = ("tu_knl.cc", "tu_cmd_buffer.cc", "tu_cmd_buffer.h", "tu_device.cc", "tu_device.h", "tu_image.cc", "tu_wsi.h", "libsync.h",
               "freedreno_layout.h", "fd6_layout.c", "meson.build")


def shaders():
    """The driver keeps prepared shaders under a number of its own. As it comes, that is a new one for every build, and then every
    phone prepares all shaders of all games again, 25,000 for a large one. This one stays until something changes them."""
    kept = [SOURCE.name] + [text for change in CHANGES if not change[0].endswith(NOT_SHADERS) for text in change]
    return hashlib.sha256("\0".join(kept).encode()).hexdigest()[:32]


def change():
    for name, old, new in CHANGES:
        file = SOURCE / name
        text = file.read_text(encoding="utf-8")
        if new in text:
            continue
        if text.count(old) != 1:
            sys.exit(f"{name} is not the file these changes are for")
        file.write_text(text.replace(old, new), encoding="utf-8", newline="\n")


def tool(pattern, folder=SDK):
    found = sorted(folder.glob(pattern))
    if not found:
        sys.exit(f"{pattern} is missing in {folder}")
    return found[-1].as_posix()


def cross_file():
    bin_ = (NDK / "bin").as_posix()
    # Mesa has stand-ins for those of Android's own headers that apps do not get.
    stub = (SOURCE / "include/android_stub").as_posix()
    flags = f"['--target=aarch64-linux-android30', '-fPIC', '-O2', '-Wno-error', '-isystem', '{stub}']"
    link = "['--target=aarch64-linux-android30', '-static-libstdc++', '-Wl,-z,max-page-size=16384', '-Wl,--gc-sections', '-llog']"
    file = BUILD / "android.ini"
    file.write_text(f"""[binaries]
c = '{bin_}/clang.exe'
cpp = '{bin_}/clang++.exe'
ar = '{bin_}/llvm-ar.exe'
strip = '{bin_}/llvm-strip.exe'
nm = '{bin_}/llvm-nm.exe'
flex = '{tool("win_flex.exe", BUILD / "tools/flexbison")}'
bison = '{tool("win_bison.exe", BUILD / "tools/flexbison")}'
glslangValidator = '{tool("emulator/**/glslangValidator.exe")}'
pkg-config = 'none'
[built-in options]
c_args = {flags}
cpp_args = {flags}
c_link_args = {link}
cpp_link_args = {link}
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8-a'
endian = 'little'
""")
    return file


def main():
    change()
    file, text = SOURCE / "src/freedreno/vulkan/playcrest.h", f'#define TU_BUILD_ID_OVERRIDE "{shaders()}"\n'
    if not file.exists() or file.read_text() != text:
        file.write_text(text, newline="\n")
    out = BUILD / "out"
    ninja = tool("cmake/*/bin/ninja.exe")
    extra = [pathlib.Path(tool("emulator/**/glslangValidator.exe")).parent, BUILD / "tools/flexbison", NDK / "bin"]
    environment = {**os.environ, "NINJA": ninja, "PATH": os.pathsep.join(map(str, extra)) + os.pathsep + os.environ["PATH"]}
    with open(BUILD / "build.log", "w") as log:
        if not (out / "build.ninja").exists():
            done = subprocess.run([sys.executable, "-I", str(MESON), "setup", "--cross-file", str(cross_file()), "--buildtype", "release",
                                   "--wrap-mode", "nodownload",  # meson would fetch other projects by itself
                                   *(f"-D{x}" for x in OPTIONS), str(out), str(SOURCE)], env=environment, stdout=log, stderr=log)
            if done.returncode:
                sys.exit("not configured, see engine/build/mesa/build.log")
        jobs = str(max(2, (os.cpu_count() or 4) - 4))
        done = subprocess.run([ninja, "-C", str(out), "-j", jobs, "-k", "0", *sys.argv[1:]], env=environment, stdout=log, stderr=log)
    if done.returncode:
        sys.exit("not built, see engine/build/mesa/build.log")
    app = HERE.parent / "app/src/main/jniLibs/arm64-v8a/libturnip.so"
    subprocess.run([NDK / "bin/llvm-strip.exe", "--strip-unneeded", "-o", app, out / "src/freedreno/vulkan/libvulkan_freedreno.so"], check=True)
    print(f"{app}: {app.stat().st_size} bytes")


if __name__ == "__main__":
    main()
