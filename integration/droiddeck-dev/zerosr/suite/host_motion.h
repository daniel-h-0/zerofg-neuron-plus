/* The four-phase resolve (tsr=0). Observe the pushed prior flag, not the advertised setting. */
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
        settings("off","tsr=0");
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

/* The recursive accumulator (jsr_acc.h). */
static int acc_fault;
static VkResult VKAPI_CALL reject_acc_layout(VkDevice dev, const VkDescriptorSetLayoutCreateInfo *ci,
        const VkAllocationCallbacks *alloc, VkDescriptorSetLayout *layout) {
    if (ci->bindingCount == ACC_TAPS && (ci->pBindings[0].stageFlags & VK_SHADER_STAGE_VERTEX_BIT)) {   /* the older motion layout has as many */
        ++acc_fault;
        *layout = VK_NULL_HANDLE;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return vkCreateDescriptorSetLayout(dev,ci,alloc,layout);
}
static VkResult VKAPI_CALL reject_acc_target(VkDevice dev, const VkFramebufferCreateInfo *ci,
        const VkAllocationCallbacks *alloc, VkFramebuffer *fb) {
    if (ci->renderPass == g_acc_prog.rp_half && g_acc_prog.rp_half) {
        ++acc_fault;
        *fb = VK_NULL_HANDLE;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return vkCreateFramebuffer(dev,ci,alloc,fb);
}
static void test_accumulator(void) {
    const struct vk_api saved = g_vk;
    for (int mode = 0; mode < 3; ++mode) {
        jsr_destroy();
        assert(!g_acc_prog.state && !g_acc.state && !g_acc.pool);
        settings("off","temporal_detail=1");
        const unsigned locked = live_locked, detail = live_detail;
        if (mode == 0) g_vk.CreateDescriptorSetLayout = reject_acc_layout;
        if (mode == 1) g_vk.CreateFramebuffer = reject_acc_target;
        acc_fault = 0;
        for (int i = 0; i < 10; ++i) {
            phase_at(200+i,127,79);
            assert(abs(draw(127,79,191,119,75,0)-75) <= 1);
        }
        g_vk = saved;
        if (mode < 2) {      /* the four-phase resolve takes over, and the fault is not retried */
            assert(acc_fault == 1 && g_acc.state <= 0 && !g_acc.pool && !g_acc.i.hist[0].img);
            assert(g_motion_history.valid && g_motion_history.frame == 209);
            assert(live_detail > detail && live_detail - detail == live_locked - locked);
            continue;
        }
        assert(live_locked > locked && live_detail == detail && !g_detail_attempted);
        assert(!acc_fault && g_acc.state == 1 && g_acc.c.valid && g_acc.c.head == g_jsr_head);
        assert(!g_motion_history.pool);
        /* A repeated present shows the same picture and adds nothing. */
        struct jsr_acc_cursor c = g_acc.c;
        assert(abs(draw(127,79,191,119,75,0)-75) <= 1 && !memcmp(&c,&g_acc.c,sizeof(c)));
        /* Gaps: every frame that arrives still goes into the history. */
        for (int i = 211; i <= 229; i += 2) {
            phase_at(i,127,79);
            assert(abs(draw(127,79,191,119,75,0)-75) <= 1);
            assert(g_acc.c.bank != c.bank && g_acc.c.valid && g_acc.c.head == g_jsr_head);
            c = g_acc.c;
        }
        /* A cut: the new picture at once. */
        phase_at(230,127,79);
        assert(abs(draw(127,79,191,119,190,0)-190) <= 1);
        /* Another output size starts over: spatial until eight frames are seen. */
        for (int i = 231; i <= 240; ++i) {
            phase_at(i,127,79);
            assert(abs(draw(127,79,171,107,190,0)-190) <= 1);
            assert(!!g_acc.c.valid == (i >= 238));
        }
        assert(g_acc.ow == 171 && g_acc.oh == 107);
        /* The switch to the older route and back. */
        settings("off","tsr=0");
        assert(!g_acc.c.valid);
        for (int i = 241; i <= 243; ++i) {
            phase_at(i,127,79);
            assert(abs(draw(127,79,171,107,190,0)-190) <= 1 && !g_acc.c.valid);
        }
        settings("off","");
        phase_at(244,127,79);
        assert(abs(draw(127,79,171,107,30,0)-30) <= 1 && g_acc.c.valid);
        /* An idle ledger keeps its pattern, but labels nothing. Phase 0 must not match it. */
        assert(g_acc_label[g_jsr_head].pattern == 1);
        phase_at(248,127,79);
        FILE *ledger = fopen("ledger.bin","r+b");
        const uint32_t idle = 0;
        assert(ledger && !fseek(ledger,offsetof(struct jitter_shm_state,flags),SEEK_SET) &&
               fwrite(&idle,sizeof(idle),1,ledger) == 1 && !fclose(ledger));
        assert(abs(draw(127,79,171,107,30,0)-30) <= 1 && !g_acc.c.valid);
        assert(!g_acc_label[g_jsr_head].pattern);
    }
    jsr_destroy();
    printf("PASS accumulator fallback, repeats, gaps, cut and resize\n");
}
