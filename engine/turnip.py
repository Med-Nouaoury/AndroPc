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


FEWER = """/* Playcrest: a texture whose largest levels nobody will ever use, see playcrest_levels_less() in the DirectX 12 layer. All levels
 * keep their numbers, so that nothing else has to know, but those get no memory: the first one that is used lies at the start.
 */
static void
playcrest_leave_out(struct fdl_layout *layout, uint32_t less, uint32_t layers, bool tight)
{
   if (!less)
      return;
   const uint32_t gone = layout->slices[less].offset & ~4095u;
   for (uint32_t i = 0; i < layout->mip_levels; i++)
      layout->slices[i].offset = i < less ? 0 : layout->slices[i].offset - gone;
   layout->layer_size = align64(layout->layer_size - gone, 4096);
   layout->size = tight ? layout->size - gone : layout->layer_size * layers;
}

"""


TIGHT = """      /* Playcrest: PLAYCREST_IMAGE_FEWER_SHIFT of the DirectX 12 layer, no flag of Vulkan */
      const uint32_t less = MIN2((image->vk.create_flags >> 28) & 3, image->vk.mip_levels - 1);
      const bool leaves_out = less && image->vk.image_type == VK_IMAGE_TYPE_2D && !plane_layouts && modifier == DRM_FORMAT_MOD_INVALID &&
          tu6_plane_count(image->vk.format) == 1 && !params.is_3d && !params.sparse && params.nr_samples == 1 && !layout->ubwc && layout->layer_first;
      if (leaves_out)
         playcrest_leave_out(layout, less, params.array_size, false);

      /* Playcrest: small textures that are only read, see engine/turnip.py. The app says how short their rows may be. */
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
         playcrest_leave_out(&tight, leaves_out ? less : 0, params.array_size, tight_rows && params.array_size == 1);
         if (tight.size <= 32768 && tight.size * 2 <= layout->size)
            *layout = tight;
      }

"""


WAYS = """   /* Playcrest: PLAYCREST_OLD names the ways of the original driver to keep, see engine/turnip.py. With PLAYCREST_TRY every
    * second device of a program has those of its letters, so that a test compares both ways while the chip's clock is the same:
    * new, old, old, new, because where things lie in memory gives the first and the second one different speeds by itself.
    */
   static uint32_t playcrest_devices;
   const char *old_ways = getenv("PLAYCREST_OLD"), *try_ways = getenv("PLAYCREST_TRY");
   const uint32_t number = p_atomic_inc_return(&playcrest_devices);
   const auto old_way = [&](char letter) {
      return (old_ways && strchr(old_ways, letter)) || (try_ways && (number % 4 == 2 || number % 4 == 3) && strchr(try_ways, letter));
   };
   device->old_pages = old_way('p');
   device->old_wide = old_way('w');
   device->old_hidden = old_way('h');
   device->old_heavy = true; /* 13% slower on an Adreno 750 */
   if (try_ways && *try_ways)
      fprintf(stderr, "Playcrest: device %u old pages %d wide %d hidden %d\\n", number, device->old_pages, device->old_wide, device->old_hidden);

"""


LATER = """/* Playcrest: memory that a program gets piece by piece, when it first touches each, see engine/later.h. For the chip the whole
 * place is there from the start. Where nothing is yet, it reads zeros from a page of the kernel's own.
 */
#include "later.h"

struct kgsl_later {
   int chip;
   uint32_t id; /* of the place */
   uint32_t flags;
   struct vk_memory_budget *budget;
};

static uint32_t
later_give(struct later_place *place, size_t offset, size_t size)
{
   const struct kgsl_later *how = static_cast<const struct kgsl_later *>(place->owner);
   struct kgsl_gpumem_alloc_id piece = {
      .flags = how->flags,
      .size = size,
   };
   /* When the phone has nothing left for a moment, it may have something in the next. */
   for (int turn = 0; safe_ioctl(how->chip, IOCTL_KGSL_GPUMEM_ALLOC_ID, &piece); turn++) {
      const struct timespec moment = { .tv_sec = 0, .tv_nsec = 10000000 };
      if (turn == 20)
         return 0;
      nanosleep(&moment, NULL);
   }
   struct kgsl_gpumem_bind_range range = {
      .child_offset = 0,
      .target_offset = offset,
      .length = size,
      .child_id = piece.id,
      .op = KGSL_GPUMEM_RANGE_OP_BIND,
   };
   struct kgsl_gpumem_bind_ranges bind = {
      .ranges = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&range)),
      .ranges_nents = 1,
      .ranges_size = sizeof(range),
      .id = how->id,
      .flags = 0,
   };
   /* The chip first: as soon as the processor can write there, another thread may have the chip read it. */
   if (safe_ioctl(how->chip, IOCTL_KGSL_GPUMEM_BIND_RANGES, &bind) ||
       mmap(place->start + offset, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, how->chip, static_cast<off_t>(piece.id) << 12) == MAP_FAILED) {
      struct kgsl_gpumem_free_id free_req = { .id = piece.id };
      safe_ioctl(how->chip, IOCTL_KGSL_GPUMEM_FREE_ID, &free_req);
      return 0;
   }
   vk_memory_budget_add(how->budget, 0, size);
   return piece.id;
}

/* Then the memory comes as before, all at once. A game that was slow for that reason once looked as if this did not help. */
static bool
kgsl_later_refused(uint64_t size, const char *why)
{
   static int said;
   if (__atomic_fetch_add(&said, 1, __ATOMIC_RELAXED) < 8)
      fprintf(stderr, "Playcrest later: refused %u MB, %s\\n", (unsigned)(size >> 20), why);
   return false;
}

static bool
kgsl_bo_init_later(struct tu_device *dev, struct vk_object_base *base, struct tu_bo **out_bo, uint64_t size,
                   VkMemoryPropertyFlags mem_property, const char *name)
{
   const int chip = dev->physical_device->local_fd;
   const VkMemoryPropertyFlags good = VK_MEMORY_PROPERTY_HOST_CACHED_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
   if (!dev->physical_device->has_sparse || (mem_property & good) != good)
      return kgsl_later_refused(size, "another kind");

   struct kgsl_gpuobj_alloc whole = {
      .size = size,
      .flags = KGSL_MEMFLAGS_VBO | (20 << KGSL_MEMALIGN_SHIFT), /* at whole MB */
   };
   if (safe_ioctl(chip, IOCTL_KGSL_GPUOBJ_ALLOC, &whole))
      return kgsl_later_refused(size, "no place");
   struct kgsl_gpumem_get_info info = { .id = whole.id };
   struct kgsl_later *how = static_cast<struct kgsl_later *>(calloc(1, sizeof(*how)));
   struct later_place *place = NULL;
   if (how && !safe_ioctl(chip, IOCTL_KGSL_GPUMEM_GET_INFO, &info)) {
      how->chip = chip;
      how->id = whole.id;
      how->flags = KGSL_MEMFLAGS_IOCOHERENT | (KGSL_CACHEMODE_WRITEBACK << KGSL_CACHEMODE_SHIFT);
      how->budget = dev->physical_device->memory_budget;
      place = later_add(size, how);
   }
   if (!place) {
      struct kgsl_gpuobj_free free_req = { .id = whole.id };
      safe_ioctl(chip, IOCTL_KGSL_GPUOBJ_FREE, &free_req);
      free(how);
      return kgsl_later_refused(size, "no room in the list");
   }

   struct tu_bo *bo = tu_device_lookup_bo(dev, whole.id);
   assert(bo && bo->gem_handle == 0);
   *bo = (struct tu_bo) {
      .gem_handle = whole.id,
      .size = size,
      .iova = info.gpuaddr,
      .map = place->start,
      .later = place,
      .name = tu_debug_bos_add(dev, size, name),
      .refcnt = 1,
      .shared_fd = -1,
      .never_unmap = true,
      .base = base,
   };
   tu_dump_bo_init(dev, bo);
   *out_bo = bo;
   TU_RMV(bo_allocate, dev, bo);
   return true;
}

/* For what only the chip uses: our DirectX 12 layer says which part of a game's heap is about to be used. */
bool
tu_later_open(struct tu_bo *bo, uint64_t offset, uint64_t size)
{
   return later_fill_part(bo->later, offset, MIN2(size, bo->size));
}

/* After the place itself is gone. */
static void
kgsl_later_finish(struct later_place *place)
{
   struct kgsl_later *how = static_cast<struct kgsl_later *>(place->owner);
   for (size_t i = 0; i * LATER_PIECE < place->size; i++) {
      struct kgsl_gpumem_free_id free_req = { .id = place->pieces[i] };
      if (free_req.id && free_req.id != LATER_JOINED)
         safe_ioctl(how->chip, IOCTL_KGSL_GPUMEM_FREE_ID, &free_req);
   }
   vk_memory_budget_sub(how->budget, 0, place->given);
   free(how);
   free(place->pieces);
   free(place);
}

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


PAGES = """/* Playcrest: memory for the chip alone, in pages of 2 MB, see engine/turnip.py. Not every phone allows this, and none
 * has always got such pages left: false is the usual way then.
 */
static const uint64_t LARGE_PAGE = 2 << 20;

static bool
kgsl_large_pages(struct tu_device *dev, struct vk_object_base *base, struct tu_bo **out_bo, uint64_t size, const char *name)
{
   static uint32_t taken, refused; /* in MB */
   const int chip = dev->physical_device->local_fd;
   /* A phone that has only refused so far would empty and give back every piece for nothing. */
   if (!p_atomic_read(&taken) && p_atomic_read(&refused) > 64)
      return false;
   struct dma_heap_allocation_data heap = {
      .len = size,
      .fd_flags = O_RDWR | O_CLOEXEC,
   };
   if (dev->physical_device->kgsl_dma_type != TU_KGSL_DMA_TYPE_DMAHEAP ||
       safe_ioctl(dev->physical_device->kgsl_dma_fd, DMA_HEAP_IOCTL_ALLOC, &heap)) {
      p_atomic_add(&refused, size >> 20);
      return false;
   }

   /* The newer way to do this (GPUOBJ_IMPORT) puts it at an address that fits pages of 1 MB only, which the chip does not have,
    * and makes the chip ask the processor's caches at every access.
    */
   struct kgsl_map_user_mem map = {
      .fd = static_cast<int>(heap.fd),
      .len = size,
      .memtype = KGSL_USER_MEM_TYPE_DMABUF,
      /* As the usual way does it for this memory: without, an Adreno 750 took a quarter longer to draw a picture */
      .flags = dev->physical_device->has_cached_coherent_memory ? KGSL_MEMFLAGS_IOCOHERENT : 0,
   };
   const uint32_t wanted = map.flags;
   struct kgsl_gpumem_get_info info = {};
   bool good = !safe_ioctl(chip, IOCTL_KGSL_MAP_USER_MEM, &map);
   if (good) {
      info.gpuaddr = map.gpuaddr;
      good = !safe_ioctl(chip, IOCTL_KGSL_GPUMEM_GET_INFO, &info) && info.id;
      if (!good) {
         struct kgsl_sharedmem_free free_req = { .gpuaddr = map.gpuaddr };
         safe_ioctl(chip, IOCTL_KGSL_SHAREDMEM_FREE, &free_req);
      } else if (map.gpuaddr % LARGE_PAGE || (info.flags & wanted) != wanted) { /* the kernel leaves out what it cannot do */
         struct kgsl_gpumem_free_id free_req = { .id = info.id };
         safe_ioctl(chip, IOCTL_KGSL_GPUMEM_FREE_ID, &free_req);
         good = false;
      }
   }
   if (good) {
      /* The kernel emptied it with the processor. Nothing of that may reach it later, over what the chip has written. */
      struct dma_buf_sync sync = { .flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_RW };
      safe_ioctl(heap.fd, DMA_BUF_IOCTL_SYNC, &sync);
   }
   close(heap.fd);
   const uint32_t before = good ? p_atomic_fetch_add(&taken, size >> 20) : p_atomic_read(&taken);
   if (!good)
      p_atomic_add(&refused, size >> 20);
   /* Now and then, for the report of a session */
   if (good && util_logbase2(before + 1) != util_logbase2(before + (size >> 20) + 1))
      fprintf(stderr, "Playcrest: large pages asked for %u MB, refused for %u\\n", before + static_cast<uint32_t>(size >> 20), p_atomic_read(&refused));
   if (!good)
      return false;

   struct tu_bo *bo = tu_device_lookup_bo(dev, info.id);
   assert(bo && bo->gem_handle == 0);
   *bo = (struct tu_bo) {
      .gem_handle = info.id,
      .size = size,
      .iova = map.gpuaddr,
      .name = tu_debug_bos_add(dev, size, name),
      .refcnt = 1,
      .shared_fd = -1,
      .base = base,
   };
   tu_dump_bo_init(dev, bo);
   *out_bo = bo;
   TU_RMV(bo_allocate, dev, bo);
   return true;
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
    # Textures without their largest levels, for a game that needs more memory than there is. FEWER must come before TIGHT, which uses it.
    ("src/freedreno/vulkan/tu_image.cc", "template <chip CHIP>\nVkResult\ntu_image_init(struct tu_device *device, struct tu_image *image,", FEWER + "template <chip CHIP>\nVkResult\ntu_image_init(struct tu_device *device, struct tu_image *image,"),
    ("src/freedreno/vulkan/tu_image.cc", "      if (TU_DEBUG(LAYOUT))\n         fdl_dump_layout(layout);", TIGHT + "      if (TU_DEBUG(LAYOUT))\n         fdl_dump_layout(layout);"),
    # Which memory is whose. A phone has one memory for everything, and the original driver gives all of it out as memory that
    # the processor can write to as well. Translated programs are slow at that unless the processor caches it, so the app has the
    # driver make it cached and coherent (tu_override_uncached_as_cache_coherent, see Windows.kt). Now there is also a kind of
    # memory for the chip alone, the first in the list, as graphics cards have it. DirectX, OpenGL and Vulkan programs all choose
    # it by themselves for pictures, shadows, textures and vertices. It is the same memory, only that the driver knows that
    # no program writes to it. It stays coherent: without, an Adreno 750 took a quarter longer for a picture. The driver's own
    # lists of commands are as in the original driver: the processor writes them once and in order.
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
     "   if (dev->physical_device->preferred_uncached_as_cached_index >= 0 &&\n"
     "       (dev->old_pages || size < (2 << 20) || mem_property != VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) &&\n"
     "       ((mem_property & replace_flags_mask) == replace_flags_match || mem_property == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {"),
    # How large the pages of that memory are. Before every access the chip looks up where a page really lies. It remembers the
    # last ones, but a page has 4 KB, and the shadows of a large game alone are 33,000 of them. The chip's other size is 2 MB. It
    # never gets that from its own kernel driver, which takes pieces of at most 1 MB and splits them. (Read in the source for
    # this chip's generation, kgsl_shmem_alloc_pages and arm_lpae_pgsize.) But Android keeps a store of memory for cameras and videos,
    # /dev/dma_heap/system, that hands out pieces of 2 MB as long as there are any, and an app may use it. So what only the chip
    # uses now comes from there. The rest at least starts at addresses that fit, as the kernel does for others' memory.
    ("src/freedreno/vulkan/tu_knl_kgsl.cc", "#include <linux/dma-heap.h>\n", "#include <linux/dma-buf.h>\n#include <linux/dma-heap.h>\n"),
    ("src/freedreno/vulkan/tu_knl_kgsl.cc", "static VkResult\nkgsl_bo_init(struct tu_device *dev,", PAGES + "static VkResult\nkgsl_bo_init(struct tu_device *dev,"),
    ("src/freedreno/vulkan/tu_knl_kgsl.cc", "   struct kgsl_gpumem_alloc_id req = {\n      .size = size,\n   };\n\n   if (mem_property & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) {",
     "   if (!dev->old_pages && !client_iova && !lazy_vma && !(flags & ~(TU_BO_ALLOC_ALLOW_DUMP | TU_BO_ALLOC_IMPLICIT_SYNC))) {\n"
     "      if (mem_property == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT && size >= LARGE_PAGE && align <= LARGE_PAGE &&\n"
     "          kgsl_large_pages(dev, base, out_bo, size, name))\n"
     "         return VK_SUCCESS;\n"
     "      if (!align)\n"
     "         align = size >= (1 << 20) ? 1 << 20 : size >= (1 << 16) ? 1 << 16 : 0;\n   }\n"
     "   /* tu_knl.cc leaves this to here, for memory that could have had large pages. */\n"
     "   if (!dev->old_pages && mem_property == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT && dev->physical_device->preferred_uncached_as_cached_index >= 0)\n"
     "      mem_property = dev->physical_device->memory.types[dev->physical_device->preferred_uncached_as_cached_index];\n\n"
     "   struct kgsl_gpumem_alloc_id req = {\n      .size = size,\n   };\n\n   if (mem_property & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) {"),
    # Memory to bring data to the chip. A game asked for 800 MB of it at once and used 76. A program that knows this driver, as our DirectX 12
    # layer does, marks what the chip never writes to, and gets it when it is touched. What cannot be done like that comes the usual way.
    ("src/freedreno/vulkan/tu_knl.h", "   TU_BO_ALLOC_NO_32B_ROLLOVER = 1 << 7,\n", "   TU_BO_ALLOC_NO_32B_ROLLOVER = 1 << 7,\n   TU_BO_ALLOC_LATER = 1 << 8, /* Playcrest, see later.h */\n"),
    ("src/freedreno/vulkan/tu_knl.h", "   uint64_t iova;\n   void *map;\n   const char *name;", "   uint64_t iova;\n   void *map;\n   struct later_place *later; /* Playcrest: its memory comes piece by piece */\n   const char *name;"),
    ("src/freedreno/vulkan/tu_device.cc", "      const struct wsi_memory_allocate_info *wsi_info =\n",
     "      /* Playcrest: PLAYCREST_MEMORY_ALLOCATE_LATER_BIT of the DirectX 12 layer */\n"
     "      if (flags_info && (flags_info->flags & 0x40000000) && !alloc_flags && pAllocateInfo->allocationSize >= (4 << 20))\n"
     "         alloc_flags |= TU_BO_ALLOC_LATER;\n\n"
     "      const struct wsi_memory_allocate_info *wsi_info =\n"),
    ("src/freedreno/vulkan/tu_device.cc", "   if (!vk_memory_budget_try_add(dev->physical_device->memory_budget, 0,\n",
     "   if (bo->later)\n      return VK_SUCCESS; /* Playcrest: every piece counts when it is there */\n"
     "   if (!vk_memory_budget_try_add(dev->physical_device->memory_budget, 0,\n"),
    ("src/freedreno/vulkan/tu_device.cc", "      vk_memory_budget_sub(device->physical_device->memory_budget, 0,\n                           mem->bo->size);\n      tu_bo_finish(device, mem->bo);\n",
     "      if (!mem->bo->later) /* Playcrest */\n"
     "         vk_memory_budget_sub(device->physical_device->memory_budget, 0,\n                              mem->bo->size);\n      tu_bo_finish(device, mem->bo);\n"),
    ("src/freedreno/vulkan/tu_knl_kgsl.cc", "static uint32_t\nkgsl_align_flag(uint64_t align)\n", LATER + "static uint32_t\nkgsl_align_flag(uint64_t align)\n"),
    ("src/freedreno/vulkan/tu_knl_kgsl.cc", "   if (flags & TU_BO_ALLOC_SHAREABLE) {\n",
     "   if (flags & TU_BO_ALLOC_LATER) {\n"
     "      const int cached = dev->physical_device->preferred_uncached_as_cached_index;\n"
     "      const VkMemoryPropertyFlags kind = mem_property == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT && cached >= 0 ? dev->physical_device->memory.types[cached] : mem_property;\n"
     "      if (!client_iova && !lazy_vma && kgsl_bo_init_later(dev, base, out_bo, size, kind, name))\n         return VK_SUCCESS;\n"
     "      flags = static_cast<enum tu_bo_alloc_flags>(flags & ~TU_BO_ALLOC_LATER);\n   }\n\n"
     "   if (flags & TU_BO_ALLOC_SHAREABLE) {\n"),
    ("src/freedreno/vulkan/tu_knl_kgsl.cc", "   if (bo->map) {\n      TU_RMV(bo_unmap, dev, bo);\n",
     "   struct later_place *place = bo->later;\n   if (place) {\n      later_remove(place);\n      bo->map = NULL;\n   }\n\n"
     "   if (bo->map) {\n      TU_RMV(bo_unmap, dev, bo);\n"),
    ("src/freedreno/vulkan/tu_knl_kgsl.cc", "   memset(bo, 0, sizeof(*bo));\n\n   safe_ioctl(dev->physical_device->local_fd, IOCTL_KGSL_GPUMEM_FREE_ID, &req);\n}",
     "   memset(bo, 0, sizeof(*bo));\n\n   safe_ioctl(dev->physical_device->local_fd, IOCTL_KGSL_GPUMEM_FREE_ID, &req);\n   if (place)\n      kgsl_later_finish(place);\n}"),
    # A heap that only the chip uses is not touched by the program. Our DirectX 12 layer announces what is about to be used of it, with a call
    # that has nothing else to do there. Parts of such a heap can also be put into another resource (tiles). The kernel only takes real
    # memory for that and not a place, so the driver looks up what was made for each part.
    ("src/freedreno/vulkan/tu_knl.h", "struct tu_bo {\n", "/* Playcrest, see tu_knl_kgsl.cc */\nbool\ntu_later_open(struct tu_bo *bo, uint64_t offset, uint64_t size);\n\nstruct tu_bo {\n"),
    ("src/freedreno/vulkan/tu_device.cc", "   return sync_cache(_device, TU_MEM_SYNC_CACHE_TO_GPU, memoryRangeCount,\n",
     "   for (uint32_t i = 0; i < memoryRangeCount; i++) {\n"
     "      VK_FROM_HANDLE(tu_device_memory, mem, pMemoryRanges[i].memory);\n"
     "      if (mem->bo->later && !tu_later_open(mem->bo, pMemoryRanges[i].offset, pMemoryRanges[i].size))\n"
     "         return VK_ERROR_OUT_OF_DEVICE_MEMORY; /* Playcrest */\n"
     "   }\n"
     "   return sync_cache(_device, TU_MEM_SYNC_CACHE_TO_GPU, memoryRangeCount,\n"),
    ("src/freedreno/vulkan/tu_knl_kgsl.cc", "   struct kgsl_gpumem_bind_range range = {\n      .child_offset = bo_offset,\n      .target_offset = vma_offset,\n",
     "   if (bo && bo->later) { /* Playcrest */\n"
     "      if (!later_fill_part(bo->later, bo_offset, size))\n"
     "         kgsl_later_refused(size, \"no memory for tiles\");\n"
     "      while (size) {\n"
     "         size_t inside, part;\n"
     "         const uint32_t made = later_made(bo->later, bo_offset, &inside, &part);\n"
     "         part = MIN2(part, size);\n"
     "         struct kgsl_gpumem_bind_range one = {\n            .child_offset = made ? inside : 0,\n            .target_offset = vma_offset,\n            .length = part,\n"
     "            .child_id = made,\n            .op = made ? KGSL_GPUMEM_RANGE_OP_BIND : KGSL_GPUMEM_RANGE_OP_UNBIND,\n         };\n"
     "         util_dynarray_append(&submit->ranges, one);\n"
     "         bo_offset += part;\n         vma_offset += part;\n         size -= part;\n"
     "      }\n      return;\n   }\n\n"
     "   struct kgsl_gpumem_bind_range range = {\n      .child_offset = bo_offset,\n      .target_offset = vma_offset,\n"),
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
    # A coarse picture of the depth lets the chip skip what is hidden, 64 points at a time. The first draw whose pixels write
    # something besides colours turned that off for the whole pass, and for the next ones, because the driver did not know yet which
    # way depth goes. But a draw that leaves the depth as it is cannot make the coarse picture wrong: only that draw has to do
    # without it. The same is true for one that writes depth, as long as the whole pass is recorded in one place: from then on the
    # way is known here, and tu_lrz_tiling_end() gives the picture up if the chip did not get to know it. In God of War this was the longest pass, 6.6 of 39 thousandths of a second, turned off at its second draw.
    ("src/freedreno/vulkan/tu_lrz.cc", "      if (cmd->state.lrz.prev_direction != TU_LRZ_UNKNOWN || !cmd->state.lrz.gpu_dir_tracking) {\n",
     "      if (cmd->state.lrz.prev_direction != TU_LRZ_UNKNOWN || !cmd->state.lrz.gpu_dir_tracking ||\n"
     "          (!cmd->device->old_hidden && /* Playcrest */\n"
     "           (!z_write_enable || (cmd->vk.level == VK_COMMAND_BUFFER_LEVEL_PRIMARY && !cmd->state.suspending && !cmd->state.resuming)))) {\n"),
    # A draw that wrote depth without the coarse picture, before the chip had learned a way: within this pass the driver knows the
    # way itself, but what a later pass finds could be from before that draw. And a recorded list that is played in the same pass
    # knows nothing of it.
    ("src/freedreno/vulkan/tu_lrz.cc", "         perf_debug(cmd->device, \"Skipping LRZ due to FS\");\n         temporary_disable_lrz = true;\n",
     "         perf_debug(cmd->device, \"Skipping LRZ due to FS\");\n         temporary_disable_lrz = true;\n"
     "         if (cmd->state.lrz.prev_direction == TU_LRZ_UNKNOWN && cmd->state.lrz.gpu_dir_tracking && z_write_enable)\n"
     "            cmd->state.rp.lrz_disable_for_next_rp = true; /* Playcrest */\n"),
    ("src/freedreno/vulkan/tu_lrz.cc", "   const bool lrz_blending_skipped_color_writes =\n      cmd->state.lrz.color_written_with_z_test &&\n",
     "   if (!cmd->device->old_hidden && cmd->state.lrz.valid && !cmd->state.lrz.gpu_dir_set && cmd->state.lrz.prev_direction != TU_LRZ_UNKNOWN)\n"
     "      tu_lrz_invalidate(cmd, \"Depth was written in a way that the chip does not know\"); /* Playcrest */\n\n"
     "   const bool lrz_blending_skipped_color_writes =\n      cmd->state.lrz.color_written_with_z_test &&\n"),
    # A program may let the processor write into these pictures, and the driver has to reach their memory for it. It cannot do that
    # with large pages, so they do not get the memory for the chip alone.
    ("src/freedreno/vulkan/tu_image.cc", "      .memoryTypeBits = (1 << type_count) - 1,\n   };\n\n   vk_foreach_struct(sType, ext, pMemoryRequirements->pNext) {\n",
     "      .memoryTypeBits = (1u << type_count) - 1,\n   };\n"
     "   if (image->vk.usage & (VK_IMAGE_USAGE_HOST_TRANSFER_BIT_EXT | VK_IMAGE_USAGE_FRAGMENT_DENSITY_MAP_BIT_EXT))\n"
     "      pMemoryRequirements->memoryRequirements.memoryTypeBits &= ~1u; /* Playcrest */\n\n"
     "   vk_foreach_struct(sType, ext, pMemoryRequirements->pNext) {\n"),
    # See shaders() below.
    ("src/freedreno/vulkan/tu_device.cc", "#include \"tu_wsi.h\"\n", "#include \"tu_wsi.h\"\n#include \"playcrest.h\"\n"),
    # Each of these has its own old way, for the test on the phone (engine/gfxtest64/pace.cpp) and for phones where it is faster.
    ("src/freedreno/vulkan/tu_device.h", "struct tu_device\n{\n   struct vk_device vk;\n   struct tu_instance *instance;\n",
     "struct tu_device\n{\n   struct vk_device vk;\n   struct tu_instance *instance;\n\n   bool old_pages, old_wide, old_hidden, old_heavy; /* Playcrest, see tu_device.cc */\n"),
    ("src/freedreno/vulkan/tu_device.cc", "   device->vk.command_buffer_ops = &tu_cmd_buffer_ops;\n", WAYS + "   device->vk.command_buffer_ops = &tu_cmd_buffer_ops;\n"),
]


# Changes in these files do not change what a shader becomes.
NOT_SHADERS = ("tu_lrz.cc", "tu_knl.cc", "tu_knl.h", "tu_knl_kgsl.cc", "tu_cmd_buffer.cc", "tu_cmd_buffer.h", "tu_device.cc", "tu_device.h", "tu_image.cc", "tu_wsi.h", "libsync.h",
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
    file, text = SOURCE / "src/freedreno/vulkan/later.h", (HERE / "later.h").read_text(encoding="utf-8")
    if not file.exists() or file.read_text(encoding="utf-8") != text:
        file.write_text(text, encoding="utf-8", newline="\n")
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
