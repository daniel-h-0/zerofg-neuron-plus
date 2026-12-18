/* Observe the pushed prior flag, not the advertised setting. */
static int motion_fresh, motion_reuse, motion_legacy;
static void VKAPI_CALL trace_motion(VkCommandBuffer cmd, VkPipelineLayout layout,
        VkShaderStageFlags stages, uint32_t offset, uint32_t size, const void *data) {
    if (layout == g_motion_program.pl) {
        const struct pc_grid_pass *pc = data;
        assert(!offset && size == sizeof(*pc));
        if (pc->pad[0]) ++motion_reuse;
        else ++motion_fresh;
    } else if (layout == g_mot_pl) {
        ++motion_legacy;
    }
    vkCmdPushConstants(cmd,layout,stages,offset,size,data);
}

/* Exercise clean fallback even if a rejected API call wrote a non-null handle. */
static unsigned motion_faults;
static VkResult VKAPI_CALL reject_motion_layout(VkDevice dev, const VkDescriptorSetLayoutCreateInfo *ci,
        const VkAllocationCallbacks *alloc, VkDescriptorSetLayout *layout) {
    if (ci->bindingCount == 9) {
        ++motion_faults;
        *layout = (VkDescriptorSetLayout)(uintptr_t)0xbad1;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return vkCreateDescriptorSetLayout(dev,ci,alloc,layout);
}

static VkResult VKAPI_CALL reject_motion_memory(VkDevice dev, const VkMemoryAllocateInfo *ci,
        const VkAllocationCallbacks *alloc, VkDeviceMemory *mem) {
    if (g_motion_history.pair[0].view && !g_motion_history.pair[1].view) {
        ++motion_faults;
        *mem = (VkDeviceMemory)(uintptr_t)0xbad2;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return vkAllocateMemory(dev,ci,alloc,mem);
}

static VkResult VKAPI_CALL reject_motion_target(VkDevice dev, const VkFramebufferCreateInfo *ci,
        const VkAllocationCallbacks *alloc, VkFramebuffer *fb) {
    if (ci->renderPass == g_motion_program.pass && g_motion_history.fb[0]) {
        ++motion_faults;
        *fb = (VkFramebuffer)(uintptr_t)0xbad3;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return vkCreateFramebuffer(dev,ci,alloc,fb);
}

static void test_motion_failures(void) {
    const struct vk_api saved = g_vk;
    for (int mode = 0; mode < 4; ++mode) {
        jsr_destroy();
        assert(!g_motion_program.pass && !g_motion_history.pool);
        settings("off","");
        if (mode == 0) g_vk.CreateDescriptorSetLayout = reject_motion_layout;
        if (mode == 1) g_vk.AllocateMemory = reject_motion_memory;
        if (mode == 2) g_vk.CreateFramebuffer = reject_motion_target;
        motion_faults = motion_fresh = motion_reuse = motion_legacy = 0;
        for (int i = 0; i < 10; ++i) {
            phase_at(41+i,127,79);
            assert(abs(draw(127,79,191,119,75,0)-75) <= 1);
            if (i < 7) assert(!g_motion_history.state && !g_motion_history.pool);
        }
        g_vk = saved;
        assert(g_motion_history.valid && g_motion_history.frame == 50);
        if (mode < 3) {
            assert(motion_faults == 1 && motion_legacy == 3 && !motion_reuse && !motion_fresh);
            assert(g_motion_history.state < 0 && !g_motion_history.pool);
            for (int i = 0; i < 2; ++i)
                assert(!g_motion_history.pair[i].img && !g_motion_history.fb[i]);
        } else {
            assert(!motion_faults && !motion_legacy && motion_reuse == 2 && motion_fresh == 1);
            assert(g_motion_history.state == 1 && g_motion_history.pair[0].w == 64 &&
                g_motion_history.pair[0].h == 40);
            int bank = g_motion_history.bank;
            draw(127,79,191,119,85,0);
            assert(g_motion_history.bank == bank && motion_reuse == 2 && motion_fresh == 1);
            /* Skip source 51. Resume only after eight complete phases, then
             * cross a second ring wrap using fresh prior data. */
            for (int i = 52; i <= 70; ++i) {
                phase_at(i,127,79);
                draw(127,79,191,119,i+10,0);
                assert(!!g_motion_history.valid == (i >= 59));
            }
            assert(motion_reuse == 13 && motion_fresh == 2);
        }
    }
    jsr_destroy();
    printf("PASS motion rollover and allocation fallback\n");
}
