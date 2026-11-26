/* SPDX-License-Identifier: MIT
 * The first drawing on the POCO X6 Pro's Mali-G615: a green triangle on blue, 64x64 RGBA8, through PanVK. The vertex
 * shader, the tiler (and its heap), the fragment shader and the render target all take part; the image is then copied to
 * memory the CPU reads, and the CPU checks it: the centre green, the corners blue, about 32 % of the pixels green.
 *
 *   vk_triangle_test [seconds to wait for HakiosCSF]
 */
#define HARNESS_NAME "vk_triangle_test"
#include "vk_harness.h"
#include "triangle/triangle_spv.h"

#define W 64u
#define H 64u
#define GREEN 0xff00ff00u   /* RGBA8 (0,255,0,255) read as a little-endian word */
#define BLUE  0xffff0000u   /* (0,0,255,255) */

#define CHECK(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { logf_(HARNESS_NAME ": %s FAILED: %d\n", #call, r_); return 1; } } while (0)

int main(int argc, char **argv)
{
	PFN_vkGetInstanceProcAddr gipa = harness_start(argc > 1 ? atoi(argv[1]) : 120);
	if (!gipa) return 2;
#define I(name) PFN_##name name = (PFN_##name)gipa(instance, #name)
	VkInstance instance = VK_NULL_HANDLE;
	I(vkCreateInstance);
	VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = HARNESS_NAME, .apiVersion = VK_API_VERSION_1_1 };
	VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
	CHECK(vkCreateInstance(&ici, NULL, &instance));
	I(vkEnumeratePhysicalDevices); I(vkGetPhysicalDeviceQueueFamilyProperties); I(vkGetPhysicalDeviceMemoryProperties);
	I(vkCreateDevice); I(vkGetDeviceProcAddr); I(vkGetPhysicalDeviceProperties);
	uint32_t count = 1;
	VkPhysicalDevice gpu = VK_NULL_HANDLE;
	VkResult er = vkEnumeratePhysicalDevices(instance, &count, &gpu);
	if ((er != VK_SUCCESS && er != VK_INCOMPLETE) || !count) { logf_(HARNESS_NAME ": no physical device\n"); return 1; }
	VkPhysicalDeviceProperties props;
	vkGetPhysicalDeviceProperties(gpu, &props);
	logf_(HARNESS_NAME ": device \"%s\"\n", props.deviceName);

	uint32_t families = 8, family = UINT32_MAX;
	VkQueueFamilyProperties qf[8];
	vkGetPhysicalDeviceQueueFamilyProperties(gpu, &families, qf);
	for (uint32_t i = 0; i < families; i++) if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { family = i; break; }
	if (family == UINT32_MAX) { say("no graphics queue"); return 1; }
	float priority = 1.0f;
	VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = family, .queueCount = 1, .pQueuePriorities = &priority };
	VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
	VkDevice dev;
	say("vkCreateDevice");
	CHECK(vkCreateDevice(gpu, &dci, NULL, &dev));
#define D(name) PFN_##name name = (PFN_##name)vkGetDeviceProcAddr(dev, #name)
	D(vkGetDeviceQueue); D(vkCreateImage); D(vkGetImageMemoryRequirements); D(vkAllocateMemory); D(vkBindImageMemory);
	D(vkCreateImageView); D(vkCreateRenderPass); D(vkCreateFramebuffer); D(vkCreateShaderModule); D(vkCreatePipelineLayout);
	D(vkCreateGraphicsPipelines); D(vkCreateBuffer); D(vkGetBufferMemoryRequirements); D(vkBindBufferMemory); D(vkMapMemory);
	D(vkCreateCommandPool); D(vkAllocateCommandBuffers); D(vkBeginCommandBuffer); D(vkCmdBeginRenderPass); D(vkCmdBindPipeline);
	D(vkCmdDraw); D(vkCmdEndRenderPass); D(vkCmdPipelineBarrier); D(vkCmdCopyImageToBuffer); D(vkEndCommandBuffer);
	D(vkCreateFence); D(vkQueueSubmit); D(vkWaitForFences); D(vkInvalidateMappedMemoryRanges);
	VkQueue queue;
	vkGetDeviceQueue(dev, family, 0, &queue);
	VkPhysicalDeviceMemoryProperties mp;
	vkGetPhysicalDeviceMemoryProperties(gpu, &mp);

	/* the render target */
	VkImageCreateInfo ii = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
		.extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
		.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED };
	VkImage image;
	CHECK(vkCreateImage(dev, &ii, NULL, &image));
	VkMemoryRequirements ireq;
	vkGetImageMemoryRequirements(dev, image, &ireq);
	uint32_t itype = UINT32_MAX, htype = UINT32_MAX;
	for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
		if ((ireq.memoryTypeBits & (1u << i)) && itype == UINT32_MAX) itype = i;
		if ((mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) && htype == UINT32_MAX) htype = i;
	}
	VkMemoryAllocateInfo imai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = ireq.size, .memoryTypeIndex = itype };
	VkDeviceMemory imem;
	CHECK(vkAllocateMemory(dev, &imai, NULL, &imem));
	CHECK(vkBindImageMemory(dev, image, imem, 0));
	VkImageViewCreateInfo vci = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image, .viewType = VK_IMAGE_VIEW_TYPE_2D,
		.format = VK_FORMAT_R8G8B8A8_UNORM, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
	VkImageView view;
	CHECK(vkCreateImageView(dev, &vci, NULL, &view));

	/* one subpass, cleared to blue, left ready for a copy */
	VkAttachmentDescription att = { .format = VK_FORMAT_R8G8B8A8_UNORM, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
		.storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL };
	VkAttachmentReference ref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
	VkSubpassDescription sub = { .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &ref };
	VkSubpassDependency dep = { .srcSubpass = 0, .dstSubpass = VK_SUBPASS_EXTERNAL, .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
		.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT, .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT };
	VkRenderPassCreateInfo rpci = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &att,
		.subpassCount = 1, .pSubpasses = &sub, .dependencyCount = 1, .pDependencies = &dep };
	VkRenderPass pass;
	CHECK(vkCreateRenderPass(dev, &rpci, NULL, &pass));
	VkFramebufferCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .attachmentCount = 1, .pAttachments = &view,
		.width = W, .height = H, .layers = 1 };
	VkFramebuffer fb;
	CHECK(vkCreateFramebuffer(dev, &fci, NULL, &fb));

	/* the pipeline: SPIR-V assembled by spirv-as (triangle/), compiled here by Mesa for the G615 */
	VkShaderModuleCreateInfo vsi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(triangle_vert), .pCode = triangle_vert };
	VkShaderModuleCreateInfo fsi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(triangle_frag), .pCode = triangle_frag };
	VkShaderModule vs, fs;
	CHECK(vkCreateShaderModule(dev, &vsi, NULL, &vs));
	CHECK(vkCreateShaderModule(dev, &fsi, NULL, &fs));
	VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
	VkPipelineLayout layout;
	CHECK(vkCreatePipelineLayout(dev, &plci, NULL, &layout));
	VkPipelineShaderStageCreateInfo stages[2] = {
		{ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs, .pName = "main" },
		{ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs, .pName = "main" },
	};
	VkPipelineVertexInputStateCreateInfo vin = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
	VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
	VkViewport vp = { 0, 0, W, H, 0, 1 };
	VkRect2D sc = { { 0, 0 }, { W, H } };
	VkPipelineViewportStateCreateInfo vps = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &vp, .scissorCount = 1, .pScissors = &sc };
	VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL,
		.cullMode = VK_CULL_MODE_NONE, .frontFace = VK_FRONT_FACE_CLOCKWISE, .lineWidth = 1.0f };
	VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
	VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xf };
	VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &cba };
	VkGraphicsPipelineCreateInfo gpci = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages,
		.pVertexInputState = &vin, .pInputAssemblyState = &ia, .pViewportState = &vps, .pRasterizationState = &rs, .pMultisampleState = &ms,
		.pColorBlendState = &cb, .layout = layout, .renderPass = pass, .subpass = 0 };
	VkPipeline pipeline;
	say("vkCreateGraphicsPipelines (Mesa compiles the two shaders for the G615)");
	CHECK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpci, NULL, &pipeline));

	/* where the CPU reads the result */
	VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = W * H * 4, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT };
	VkBuffer buffer;
	CHECK(vkCreateBuffer(dev, &bci, NULL, &buffer));
	VkMemoryRequirements breq;
	vkGetBufferMemoryRequirements(dev, buffer, &breq);
	VkMemoryAllocateInfo bmai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = breq.size, .memoryTypeIndex = htype };
	VkDeviceMemory bmem;
	CHECK(vkAllocateMemory(dev, &bmai, NULL, &bmem));
	CHECK(vkBindBufferMemory(dev, buffer, bmem, 0));
	volatile uint32_t *px = NULL;
	CHECK(vkMapMemory(dev, bmem, 0, VK_WHOLE_SIZE, 0, (void **)&px));
	for (uint32_t i = 0; i < W * H; i++) px[i] = 0xdeadbeefu;

	VkCommandPoolCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = family };
	VkCommandPool cpool;
	CHECK(vkCreateCommandPool(dev, &cpci, NULL, &cpool));
	VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cpool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
	VkCommandBuffer cmd;
	CHECK(vkAllocateCommandBuffers(dev, &cai, &cmd));
	VkCommandBufferBeginInfo cbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
	say("recording: clear blue, draw 3 vertices, copy to the buffer");
	CHECK(vkBeginCommandBuffer(cmd, &cbi));
	VkClearValue clear = { .color = { .float32 = { 0.0f, 0.0f, 1.0f, 1.0f } } };
	VkRenderPassBeginInfo rpbi = { .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = fb, .renderArea = sc,
		.clearValueCount = 1, .pClearValues = &clear };
	vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
	vkCmdDraw(cmd, 3, 1, 0, 0);
	vkCmdEndRenderPass(cmd);
	VkBufferImageCopy copy = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { W, H, 1 } };
	vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &copy);
	VkBufferMemoryBarrier hb = { .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
		.dstAccessMask = VK_ACCESS_HOST_READ_BIT, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.buffer = buffer, .size = VK_WHOLE_SIZE };
	vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1, &hb, 0, NULL);
	CHECK(vkEndCommandBuffer(cmd));

	VkFenceCreateInfo fnci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
	VkFence fence;
	CHECK(vkCreateFence(dev, &fnci, NULL, &fence));
	VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
	say("vkQueueSubmit");
	CHECK(vkQueueSubmit(queue, 1, &si, fence));
	say("vkWaitForFences (5 s)");
	CHECK(vkWaitForFences(dev, 1, &fence, VK_TRUE, 5000000000ull));
	VkMappedMemoryRange range = { .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = bmem, .size = VK_WHOLE_SIZE };
	vkInvalidateMappedMemoryRanges(dev, 1, &range);

	uint32_t green = 0, blue = 0, other = 0, canary = 0;
	for (uint32_t i = 0; i < W * H; i++) {
		if (px[i] == GREEN) green++; else if (px[i] == BLUE) blue++; else if (px[i] == 0xdeadbeefu) canary++; else other++;
	}
	uint32_t centre = px[(H / 2) * W + W / 2], c[4] = { px[0], px[W - 1], px[(H - 1) * W], px[H * W - 1] };
	logf_(HARNESS_NAME ": %u green, %u blue, %u other, %u untouched; centre %#x, corners %#x %#x %#x %#x\n", green, blue, other, canary,
	      centre, c[0], c[1], c[2], c[3]);
	/* the ASCII picture, 32x16, for the log */
	for (uint32_t y = 0; y < H; y += 4) {
		char row[W / 2 + 1];
		for (uint32_t x = 0; x < W; x += 2) { uint32_t v = px[y * W + x]; row[x / 2] = v == GREEN ? '#' : v == BLUE ? '.' : v == 0xdeadbeefu ? ' ' : '?'; }
		row[W / 2] = 0;
		logf_(HARNESS_NAME ": |%s|\n", row);
	}
	int ok = centre == GREEN && c[0] == BLUE && c[1] == BLUE && c[2] == BLUE && c[3] == BLUE && green > 1100 && green < 1500 && !canary;
	say(ok ? "TRIANGLE PASSED: the G615 drew it (vertex, tiler, fragment) and the CPU read it back"
	       : "FAILED: the image is not the triangle");
	return ok ? 0 : 3;
}
