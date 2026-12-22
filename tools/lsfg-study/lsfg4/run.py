#!/usr/bin/env -S uv run --script
# /// script
# dependencies = ["vulkan", "numpy", "pillow"]
# ///
"""Offline LSFG 4 on native Vulkan, from the user's own Lossless Scaling 3.3 lsfg-vk.dll.

    run.py <frames folder> <output folder> [--dll FILE] [--multiplier N] [--swap-order]
    run.py --benchmark 1920x1080

Frames are 0.png, 1.png, ... of one size. Writes F_K.png: fraction K/N between input F-1 and F. Shaders stay in memory.
The graph follows MAKO 5.9.0's lsfg40.cpp (GPL-3.0-or-later, Eugenio Segala and contributors); which lsfg-vk.dll
shader has which role is our inference from the interfaces (docs/dlssnr/design/2026-12-22-lsfg-3-3-and-4.md).
"""
import argparse
import math
from pathlib import Path
import struct
import sys

import numpy as np
from PIL import Image
import vulkan as vk

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import convert  # noqa: E402

LEVELS, REFINED = 10, 3  # array lengths the shaders declare
FORMATS = {2: vk.VK_FORMAT_R16G16B16A16_SFLOAT, 4: vk.VK_FORMAT_R8G8B8A8_UNORM, 7: vk.VK_FORMAT_R16G16_SFLOAT,
           9: vk.VK_FORMAT_R16_SFLOAT, 15: vk.VK_FORMAT_R8_UNORM}
RGBA8, RG16F, R16F, R8 = (FORMATS[k] for k in (4, 7, 9, 15))


def reflect(blob):
    """{binding: (kind, count, arrayed, storage format)}, push constant bytes."""
    words = struct.unpack(f"<{len(blob) // 4}I", blob)
    binding, types, constants, variables, i = {}, {}, {}, [], 5
    while i < len(words):
        n, op = words[i] >> 16, words[i] & 0xFFFF
        a = words[i + 1:i + n]
        if op == 71 and a[1] == 33:
            binding[a[0]] = a[2]
        elif op in (25, 26, 27, 28, 30, 32):
            types[a[0]] = (op, a[1:])
        elif op == 43:
            constants[a[1]] = a[2]
        elif op == 59:
            variables.append((a[1], a[0], a[2]))
        i += n
    result, push = {}, 0
    for var, pointer, storage in variables:
        if storage != 9 and var not in binding:
            continue
        op, a = types[types[pointer][1][1]]
        if storage == 9:
            push = 4 * len(a)
            continue
        count = 1
        if op == 28:
            count = constants[a[1]]
            op, a = types[a[0]]
        if op == 25:
            result[binding[var]] = ("u" if a[5] == 2 else "t", count, bool(a[3]), a[6])
        else:
            result[binding[var]] = ({26: "s", 30: "b"}[op], count, False, 0)
    return result, push


def float_weights(blob):
    """102 and 127 declare R16, which would clamp to 0..1 the unbounded weights that 103 puts through exp()."""
    words, i = list(struct.unpack(f"<{len(blob) // 4}I", blob)), 5
    while i < len(words):
        if words[i] & 0xFFFF == 25 and words[i + 8] == 14:
            words[i + 8] = 9
        i += words[i] >> 16
    return struct.pack(f"<{len(words)}I", *words)


class Img:
    def __init__(self, gpu, extent, fmt, layers=1):
        self.w, self.h, self.fmt, self.layers = *extent, fmt, layers
        self.image = vk.vkCreateImage(gpu.dev, vk.VkImageCreateInfo(
            imageType=vk.VK_IMAGE_TYPE_2D, format=fmt, extent=vk.VkExtent3D(self.w, self.h, 1), mipLevels=1,
            arrayLayers=layers, samples=1, tiling=vk.VK_IMAGE_TILING_OPTIMAL,
            usage=vk.VK_IMAGE_USAGE_SAMPLED_BIT | vk.VK_IMAGE_USAGE_STORAGE_BIT | vk.VK_IMAGE_USAGE_TRANSFER_DST_BIT |
            vk.VK_IMAGE_USAGE_TRANSFER_SRC_BIT), None)
        gpu.bind_image(self.image)
        self.views = {}
        self.gpu = gpu
        gpu.images.append(self)

    def view(self, arrayed):
        if arrayed not in self.views:
            self.views[arrayed] = vk.vkCreateImageView(self.gpu.dev, vk.VkImageViewCreateInfo(
                image=self.image, format=self.fmt,
                viewType=vk.VK_IMAGE_VIEW_TYPE_2D_ARRAY if arrayed else vk.VK_IMAGE_VIEW_TYPE_2D,
                subresourceRange=vk.VkImageSubresourceRange(vk.VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0,
                                                            self.layers if arrayed else 1)), None)
        return self.views[arrayed]


class Gpu:
    def __init__(self):
        self.instance = vk.vkCreateInstance(vk.VkInstanceCreateInfo(pApplicationInfo=vk.VkApplicationInfo(
            apiVersion=vk.VK_MAKE_VERSION(1, 3, 0))), None)
        devices = vk.vkEnumeratePhysicalDevices(self.instance)
        self.phys = next((d for d in devices if vk.vkGetPhysicalDeviceProperties(d).deviceType == 2), devices[0])
        self.properties = vk.vkGetPhysicalDeviceProperties(self.phys)
        self.name = self.properties.deviceName
        self.memory = vk.vkGetPhysicalDeviceMemoryProperties(self.phys)
        family = next(i for i, q in enumerate(vk.vkGetPhysicalDeviceQueueFamilyProperties(self.phys))
                      if q.queueFlags & vk.VK_QUEUE_COMPUTE_BIT)
        features = vk.vkGetPhysicalDeviceFeatures(self.phys)
        self.dev = vk.vkCreateDevice(self.phys, vk.VkDeviceCreateInfo(
            pQueueCreateInfos=[vk.VkDeviceQueueCreateInfo(queueFamilyIndex=family, pQueuePriorities=[1.0])],
            pEnabledFeatures=features), None)
        self.queue = vk.vkGetDeviceQueue(self.dev, family, 0)
        pool = vk.vkCreateCommandPool(self.dev, vk.VkCommandPoolCreateInfo(
            flags=vk.VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, queueFamilyIndex=family), None)
        self.cmd = vk.vkAllocateCommandBuffers(self.dev, vk.VkCommandBufferAllocateInfo(
            commandPool=pool, level=vk.VK_COMMAND_BUFFER_LEVEL_PRIMARY, commandBufferCount=1))[0]
        self.images, self.pipelines = [], {}
        kinds = [vk.VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, vk.VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                 vk.VK_DESCRIPTOR_TYPE_SAMPLER, vk.VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER]
        self.descriptors = vk.vkCreateDescriptorPool(self.dev, vk.VkDescriptorPoolCreateInfo(
            maxSets=4096, pPoolSizes=[vk.VkDescriptorPoolSize(k, 65536) for k in kinds]), None)
        self.samplers = {
            1: self.sampler(vk.VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER),
            3: self.sampler(vk.VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE)}
        self.dummies = {}

    def sampler(self, mode):
        return vk.vkCreateSampler(self.dev, vk.VkSamplerCreateInfo(
            magFilter=1, minFilter=1, mipmapMode=1, addressModeU=mode, addressModeV=mode, addressModeW=mode,
            borderColor=vk.VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK), None)

    def allocate(self, need, flags):
        kind = next(i for i in range(self.memory.memoryTypeCount) if need.memoryTypeBits >> i & 1
                    and self.memory.memoryTypes[i].propertyFlags & flags == flags)
        return vk.vkAllocateMemory(self.dev, vk.VkMemoryAllocateInfo(allocationSize=need.size, memoryTypeIndex=kind), None)

    def bind_image(self, image):
        vk.vkBindImageMemory(self.dev, image, self.allocate(vk.vkGetImageMemoryRequirements(self.dev, image),
                                                            vk.VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0)

    def buffer(self, size, usage):
        buffer = vk.vkCreateBuffer(self.dev, vk.VkBufferCreateInfo(size=size, usage=usage), None)
        memory = self.allocate(vk.vkGetBufferMemoryRequirements(self.dev, buffer), 2 | 4)
        vk.vkBindBufferMemory(self.dev, buffer, memory, 0)
        return buffer, vk.vkMapMemory(self.dev, memory, 0, size, 0)

    def dummy(self, fmt, arrayed):
        key = (fmt, arrayed)
        if key not in self.dummies:
            self.dummies[key] = Img(self, (8, 8), fmt, 8 if arrayed else 1)
        return self.dummies[key]

    def pipeline(self, rid, blob):
        if rid not in self.pipelines:
            bindings, push = reflect(blob)
            kinds = {"t": vk.VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, "u": vk.VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                     "s": vk.VK_DESCRIPTOR_TYPE_SAMPLER, "b": vk.VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER}
            layout = vk.vkCreateDescriptorSetLayout(self.dev, vk.VkDescriptorSetLayoutCreateInfo(pBindings=[
                vk.VkDescriptorSetLayoutBinding(b, kinds[k], n, vk.VK_SHADER_STAGE_COMPUTE_BIT)
                for b, (k, n, _, _) in bindings.items()]), None)
            pushes = [vk.VkPushConstantRange(vk.VK_SHADER_STAGE_COMPUTE_BIT, 0, push)] if push else []
            whole = vk.vkCreatePipelineLayout(self.dev, vk.VkPipelineLayoutCreateInfo(
                pSetLayouts=[layout], pPushConstantRanges=pushes), None)
            module = vk.vkCreateShaderModule(self.dev, vk.VkShaderModuleCreateInfo(codeSize=len(blob), pCode=blob), None)
            stage = vk.VkPipelineShaderStageCreateInfo(  # held here: the binding frees pName with it
                stage=vk.VK_SHADER_STAGE_COMPUTE_BIT, module=module, pName="main")
            pipeline = vk.vkCreateComputePipelines(self.dev, None, 1, [vk.VkComputePipelineCreateInfo(
                layout=whole, stage=stage)], None)
            self.pipelines[rid] = (bindings, push, layout, whole,
                                   pipeline[0], kinds)
        return self.pipelines[rid]

    def run(self, record):
        vk.vkBeginCommandBuffer(self.cmd, vk.VkCommandBufferBeginInfo(flags=1))
        record(self.cmd)
        vk.vkEndCommandBuffer(self.cmd)
        vk.vkQueueSubmit(self.queue, 1, [vk.VkSubmitInfo(pCommandBuffers=[self.cmd])], None)
        vk.vkQueueWaitIdle(self.queue)

    def barrier(self, cmd):
        everything = vk.VK_ACCESS_MEMORY_READ_BIT | vk.VK_ACCESS_MEMORY_WRITE_BIT
        vk.vkCmdPipelineBarrier(cmd, vk.VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, vk.VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0,
                                1, [vk.VkMemoryBarrier(srcAccessMask=everything, dstAccessMask=everything)], 0, None, 0, None)

    def clear(self, cmd):
        whole = lambda i: vk.VkImageSubresourceRange(vk.VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, i.layers)  # noqa: E731
        moves = [vk.VkImageMemoryBarrier(
            dstAccessMask=vk.VK_ACCESS_TRANSFER_WRITE_BIT, oldLayout=vk.VK_IMAGE_LAYOUT_UNDEFINED,
            newLayout=vk.VK_IMAGE_LAYOUT_GENERAL, image=i.image, subresourceRange=whole(i)) for i in self.images]
        vk.vkCmdPipelineBarrier(cmd, 1, vk.VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, None, 0, None, len(moves), moves)
        for i in self.images:
            vk.vkCmdClearColorImage(cmd, i.image, vk.VK_IMAGE_LAYOUT_GENERAL,
                                    vk.VkClearColorValue(float32=[0.0] * 4), 1, [whole(i)])
        self.barrier(cmd)


class Lsfg4:
    def __init__(self, gpu, modules, extent, swap=False):
        self.gpu, self.modules, self.swap = gpu, modules, swap
        self.extent = extent
        w, h = extent
        up = lambda x, s: max(1, (x + (1 << s) - 1) >> s)  # noqa: E731
        self.at = at = lambda level: (up(w, level), up(h, level))
        # MAKO's pyramidLevels: the deepest level still spans two texels one level down.
        levels = LEVELS
        while levels > 1 and up(min(w, h), levels + 1) < 2:
            levels -= 1
        self.levels = levels
        img = lambda e, f, n=1: Img(gpu, e, f, n)  # noqa: E731
        many = lambda shift, n, f=RGBA8: [img(at(l + shift), f, n) for l in range(levels)]  # noqa: E731
        by_step = lambda shift, n, f=RGBA8, count=LEVELS: [  # element i is level count-1-i  # noqa: E731
            img(at(count - 1 - i + shift), f, n) if count - 1 - i < levels else None for i in range(count)]
        self.source = img(extent, RGBA8, 2)
        self.output = img(extent, RGBA8)
        self.pyramid = [img(at(l), RGBA8) for l in range(LEVELS)]
        self.f7, self.f9, self.f11 = many(1, 2), many(1, 2), many(1, 4)
        self.f13, self.f15, self.f17 = many(2, 4), many(2, 4), many(2, 8)
        half, quarter = at(1), at(2)
        self.ui19, self.ui21, self.ui23, self.ui25 = img(half, RGBA8, 2), *(img(quarter, RGBA8, 2) for _ in range(3))
        self.mask, self.history = img(half, R8), img(half, R16F)
        self.tail = img(quarter, R16F, 2)
        self.scratch = {b: by_step(s, n) for b, s, n in (
            (31, 2, 3), (33, 3, 4), (35, 3, 4), (37, 3, 4), (39, 3, 4), (41, 2, 4),
            (59, 2, 2), (61, 3, 2), (63, 3, 2), (65, 3, 2), (67, 2, 2))}
        self.scratch |= {b: by_step(s, 4, count=REFINED) for b, s in ((83, 2), (85, 3), (87, 3), (89, 3), (91, 2))}
        self.motion = [by_step(2, 1, RG16F) for _ in range(2)]
        self.refined = [by_step(2, 1, RG16F, REFINED) for _ in range(2)]
        self.blend = [by_step(2, 2, R16F) for _ in range(2)]
        self.sets, self.constants = {}, {}

    def constant(self, source, timestamp):
        key = (source, timestamp)
        if key not in self.constants:
            buffer, memory = self.gpu.buffer(24, vk.VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)
            memory[:24] = struct.pack("<fIIIff", timestamp, source, 0, 0, 1.0, 0.0)
            self.constants[key] = buffer
        return self.constants[key]

    def dispatch(self, cmd, rid, images, extent, tile, push=(), source=0, timestamp=0.5):
        gpu = self.gpu
        bindings, push_size, layout, whole, pipeline, kinds = gpu.pipeline(rid, self.modules[rid])
        key = (rid, source, timestamp, tuple(tuple(id(x) for x in v) for v in images.values()))
        if key not in self.sets:
            assert set(images) == {b for b, v in bindings.items() if v[0] in "tu"}, (rid, bindings)
            descriptors = vk.vkAllocateDescriptorSets(gpu.dev, vk.VkDescriptorSetAllocateInfo(
                descriptorPool=gpu.descriptors, pSetLayouts=[layout]))[0]
            writes = []
            for b, (kind, count, arrayed, fmt) in bindings.items():
                fields = dict(dstSet=descriptors, dstBinding=b, descriptorCount=count, descriptorType=kinds[kind])
                if kind == "s":
                    fields["pImageInfo"] = [vk.VkDescriptorImageInfo(sampler=gpu.samplers[b])]
                elif kind == "b":
                    fields["pBufferInfo"] = [vk.VkDescriptorBufferInfo(self.constant(source, timestamp), 0, 24)]
                else:
                    want = FORMATS[fmt] if kind == "u" else RGBA8
                    given = (list(images[b]) + [None] * count)[:count]
                    for image in given:
                        assert image is None or kind == "t" or image.fmt == want, (rid, b, fmt)
                    fields["pImageInfo"] = [vk.VkDescriptorImageInfo(
                        None, (x or gpu.dummy(want, arrayed)).view(arrayed), vk.VK_IMAGE_LAYOUT_GENERAL) for x in given]
                writes.append(vk.VkWriteDescriptorSet(**fields))
            vk.vkUpdateDescriptorSets(gpu.dev, len(writes), writes, 0, None)
            self.sets[key] = descriptors
        if cmd is None:
            return
        vk.vkCmdBindPipeline(cmd, vk.VK_PIPELINE_BIND_POINT_COMPUTE, pipeline)
        vk.vkCmdBindDescriptorSets(cmd, vk.VK_PIPELINE_BIND_POINT_COMPUTE, whole, 0, 1, [self.sets[key]], 0, None)
        if push_size:
            data = vk.ffi.new("uint32_t[]", (list(push) + [0] * 4)[:push_size // 4])
            vk.vkCmdPushConstants(cmd, whole, vk.VK_SHADER_STAGE_COMPUTE_BIT, 0, push_size, data)
        x, y = tile if isinstance(tile, tuple) else (tile, tile)
        vk.vkCmdDispatch(cmd, math.ceil(extent[0] / x), math.ceil(extent[1] / y), 1)
        gpu.barrier(cmd)

    def prepass(self, cmd, s):
        at, sc, levels = self.at, self.scratch, self.levels
        run = lambda rid, images, extent, tile, *push: self.dispatch(cmd, rid, images, extent, tile, push, s)  # noqa: E731
        pyramid, deep = self.pyramid[:7], self.pyramid[7:]
        run(101, {6: pyramid, 7: deep}, at(6), 8)
        for l in range(levels):
            run(104, {6: pyramid, 8: deep, 7: self.f7}, at(l + 1), 8, 0, l)
            run(105, {8: self.f7, 9: self.f9}, at(l + 1), 8, 0, l)
            run(106, {8: self.f7, 10: self.f9, 11: self.f11}, at(l + 1), 8, 0, l)
            run(107, {12: self.f11, 13: self.f13}, at(l + 2), 8, 0, l)
            run(108, {12: self.f11, 14: self.f13, 15: self.f15}, at(l + 2), 8, 0, l)
            run(109, {16: self.f15, 17: self.f17}, at(l + 2), 8, 0, l)
        run(110, {12: self.f11, 19: [self.ui19]}, at(1), 8)
        run(111, {20: [self.ui19], 30: [self.history], 21: [self.ui21]}, at(2), 8)
        run(112, {22: [self.ui21], 23: [self.ui23]}, at(2), 8)
        run(113, {24: [self.ui23], 25: [self.ui25]}, at(2), 8)
        run(114, {26: [self.ui25], 27: [self.mask], 29: [self.history]}, at(1), 8)
        tile = (8, 4)
        for side in range(2):
            order = side ^ self.swap
            motion, refined, blend = self.motion[side], self.refined[side], self.blend[side]
            for l in reversed(range(levels)):
                i, near, far = LEVELS - 1 - l, at(l + 2), at(l + 3)
                push = (int(l == levels - 1), i, order)
                run(115, {18: self.f17, 44: motion, 31: sc[31]}, near, tile, *push)
                for rid, a, b, e in ((116, 31, 33, far), (117, 33, 35, far), (118, 35, 37, far), (119, 37, 39, far),
                                     (120, 39, 41, near)):
                    run(rid, {a + 1: sc[a], b: sc[b]}, e, tile, *push)
                run(121, {42: sc[41], 44: motion, 43: motion}, near, tile, *push)
                if l < REFINED:
                    j = REFINED - 1 - l
                    push3 = (int(l == min(REFINED, levels) - 1), j, order)
                    run(128, {18: self.f17, 94: refined, 83: sc[83]}, near, tile, *push3)
                    for rid, a, b, e in ((129, 83, 85, far), (130, 85, 87, far), (131, 87, 89, far), (132, 89, 91, near)):
                        run(rid, {a + 1: sc[a], b: sc[b]}, e, tile, *push3)
                    run(133, {92: sc[91], 94: refined, 93: refined}, near, tile, *push3)
                run(122, {18: self.f17, 44: motion, 94: refined, 59: sc[59]}, near, tile, *push)
                for rid, a, b, e in ((123, 59, 61, far), (124, 61, 63, far), (125, 63, 65, far), (126, 65, 67, near)):
                    run(rid, {a + 1: sc[a], b: sc[b]}, e, tile, *push)
                run(127, {58: blend, 68: sc[67], 69: blend}, near, tile, *push)
        (a, b), (ra, rb), (ba, bb) = self.motion, self.refined, self.blend
        run(102, {70: ba, 82: bb, 94: ra, 106: rb, 107: [self.tail]}, at(2), 16)

    def synthesize(self, cmd, s, timestamp):
        (a, b), (ra, rb), (ba, bb) = self.motion, self.refined, self.blend
        self.dispatch(cmd, 103, {4: [self.source], 28: [self.mask], 44: a, 58: b, 70: ba, 82: bb, 94: ra, 106: rb,
                                 108: [self.tail], 109: [self.output]}, self.extent, 16, (), s, timestamp)


def benchmark(gpu, modules, extent, rounds=200):
    """Median GPU ms of the per-real-frame and per-generated-frame work; a full barrier follows every dispatch."""
    model = Lsfg4(gpu, modules, extent)
    for s in range(2):
        model.prepass(None, s)
        model.synthesize(None, s, 0.5)
    gpu.run(gpu.clear)
    queries = vk.vkCreateQueryPool(gpu.dev, vk.VkQueryPoolCreateInfo(queryType=vk.VK_QUERY_TYPE_TIMESTAMP, queryCount=3), None)
    samples = []
    for n in range(rounds + 50):
        def record(cmd):
            vk.vkCmdResetQueryPool(cmd, queries, 0, 3)
            stamp = lambda i: vk.vkCmdWriteTimestamp(cmd, vk.VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, queries, i)  # noqa: E731
            stamp(0)
            model.prepass(cmd, n % 2)
            stamp(1)
            model.synthesize(cmd, n % 2, 0.5)
            stamp(2)
        gpu.run(record)
        out = vk.ffi.new("uint64_t[3]")
        vk.vkGetQueryPoolResults(gpu.dev, queries, 0, 3, 24, out, 8, vk.VK_QUERY_RESULT_64_BIT | vk.VK_QUERY_RESULT_WAIT_BIT)
        if n >= 50:
            samples.append((out[1] - out[0], out[2] - out[1]))
    real, generated = np.median(np.array(samples, np.float64), axis=0) * gpu.properties.limits.timestampPeriod / 1e6
    print(f"{gpu.name}: {extent[0]}x{extent[1]}, {model.levels} levels: {real:.3f} ms per real frame, "
          f"{generated:.3f} ms per generated frame")


def halve(pixels):
    """Our stand-in for the first stage the DLL does not carry: a 2x2 average, edges repeated."""
    h, w = pixels.shape[:2]
    pixels = np.pad(pixels, ((0, h & 1), (0, w & 1), (0, 0)), mode="edge")
    return (pixels[::2, ::2] + pixels[1::2, ::2] + pixels[::2, 1::2] + pixels[1::2, 1::2]) / 4


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("frames", type=Path, nargs="?")
    parser.add_argument("output", type=Path, nargs="?")
    parser.add_argument("--benchmark", metavar="WxH", help="GPU time on empty frames instead of rendering")
    parser.add_argument("--dll", type=Path)
    parser.add_argument("--multiplier", type=int, default=2)
    parser.add_argument("--swap-order", action="store_true", help="give direction A the other Order value")
    args = parser.parse_args()
    dll = args.dll or convert.find_default_dll()
    modules = convert.extract_spv_from_pe(Path(dll).read_bytes())
    if not set(range(101, 134)) <= set(modules):
        sys.exit("this lsfg-vk.dll has no LSFG 4 shaders")
    for rid in (102, 127):
        modules[rid] = float_weights(modules[rid])
    if args.benchmark:
        benchmark(Gpu(), modules, tuple(map(int, args.benchmark.split("x"))))
        return
    if args.output is None:
        parser.error("give a frames folder and an output folder")
    paths = sorted(args.frames.glob("*.png"), key=lambda p: int(p.stem))
    frames = [np.asarray(Image.open(p).convert("RGBA")) for p in paths]
    h, w = frames[0].shape[:2]
    gpu = Gpu()
    model = Lsfg4(gpu, modules, (w, h), args.swap_order)
    upload, upload_map = gpu.buffer(w * h * 12, vk.VK_BUFFER_USAGE_TRANSFER_SRC_BIT)
    download, download_map = gpu.buffer(w * h * 4, vk.VK_BUFFER_USAGE_TRANSFER_DST_BIT)
    model.prepass(None, 0)  # creates every descriptor set, so the stand-in images exist before the clear
    model.synthesize(None, 0, 0.5)
    gpu.run(gpu.clear)
    args.output.mkdir(parents=True, exist_ok=True)

    def region(offset, image, layer=0):
        return vk.VkBufferImageCopy(offset, 0, 0, vk.VkImageSubresourceLayers(1, 0, layer, 1), vk.VkOffset3D(0, 0, 0),
                                    vk.VkExtent3D(image.w, image.h, 1))

    for index, frame in enumerate(frames):
        s = index % 2
        data, copies, level = [frame.tobytes()], [(model.source, 0, s)], frame.astype(np.float32)
        offset = len(data[0])
        for image in model.pyramid[:7]:
            packed = np.rint(level).astype(np.uint8).tobytes()
            copies.append((image, offset, 0))
            data.append(packed)
            offset += len(packed)
            level = halve(level)
        joined = b"".join(data)
        upload_map[:len(joined)] = joined

        def ingest(cmd):
            for image, at, layer in copies:
                vk.vkCmdCopyBufferToImage(cmd, upload, image.image, vk.VK_IMAGE_LAYOUT_GENERAL, 1,
                                          [region(at, image, layer)])
            gpu.barrier(cmd)
            model.prepass(cmd, s)

        gpu.run(ingest)
        if index == 0:
            continue
        for k in range(1, args.multiplier):
            def generate(cmd):
                model.synthesize(cmd, s, k / args.multiplier)
                vk.vkCmdCopyImageToBuffer(cmd, model.output.image, vk.VK_IMAGE_LAYOUT_GENERAL, download, 1,
                                          [region(0, model.output)])
            gpu.run(generate)
            pixels = np.frombuffer(bytes(download_map[:w * h * 4]), np.uint8).reshape(h, w, 4)
            Image.fromarray(pixels[..., :3]).save(args.output / f"{index}_{k}.png")
    print(f"{gpu.name}: {w}x{h}, {model.levels} levels, {len(frames)} frames, x{args.multiplier}")


if __name__ == "__main__":
    main()
