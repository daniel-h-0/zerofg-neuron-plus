/* Included by host_chain.c with ZERO_HTP_DIRECT_R8. The test owns both
 * coherent output slots and the simulated clock. No FastRPC service runs. */
#if !JSR_DIRECT_R8
#error This test needs a DroidDeck build with the direct-cell hooks
#endif

enum { CELL_WIDTH = 1920, CELL_HEIGHT = 1080, CELL_BYTES = CELL_WIDTH * CELL_HEIGHT * 4 };

static int correction(int x, int y, uint64_t source) {
    return 96 + (int)((13u*x + 23u*y + 29u*source) % 64);
}

/* Use the producer's row-major layout within each 3x3 or 4x4 cell.
 * The shader computes the inverse independently using constant strides. */
static void publish_slot(struct jsr_sample sample, int folded) {
    pthread_mutex_lock(&g_npu_mu);
    assert(g_npu_thr_alive && !g_npu_req_pending);
    int slot = 1 - g_npu_out_ready_idx;
    int side = g_npu_buf_iw == 1280 ? 3 : 4;
    assert(!folded || (g_r8.active && sample.source > g_r8.reader[slot]));
    uint8_t *bytes = g_npu_out_ptr[slot];
    for (int y = 0; y < CELL_HEIGHT; ++y) {
        for (int x = 0; x < CELL_WIDTH; ++x) {
            int block = (y/side) * (CELL_WIDTH/side) + x/side;
            int pos = folded ? block * side * side + (y%side) * side + x%side
                             : y * CELL_WIDTH + x;
            bytes[pos] = (uint8_t)correction(x,y,sample.source);
        }
    }
    g_npu_out_iw = g_npu_buf_iw;
    g_npu_out_ih = g_npu_buf_ih;
    g_npu_out_ow = CELL_WIDTH;
    g_npu_out_oh = CELL_HEIGHT;
    g_npu_out_side = side;
    g_npu_out_source = sample.source;
    g_npu_out_ns = sample.time;
    g_r8.cell[slot] = folded;
    g_npu_out_ready_idx = slot;
    g_npu_out_valid = 1;
    pthread_mutex_unlock(&g_npu_mu);
}

static void verify_pixels(const uint8_t *rgba, int base, uint64_t source, int detail) {
    /* The fixture is a uniform field. With zero difference between opposite
     * taps, aligned Detail halves the excursion beyond the single input
     * value. Keep checking every pixel against the original source ticket. */
    const float gain = detail ? .5f : 1.f;
    for (int y = 0; y < CELL_HEIGHT; ++y) {
        for (int x = 0; x < CELL_WIDTH; ++x, rgba += 4) {
            int byte = source ? correction(x,y,source) : 128;
            int expected = base + (int)lroundf((byte - 128) * .46f * 255 / 127 * gain);
            for (int c = 0; c < 3; ++c) assert(abs(rgba[c] - expected) <= 1);
            assert(rgba[3] == 255);
        }
    }
}

struct held_frame {
    VkCommandBuffer command;
    VkFence fence;
    VkEvent gate;
    uint64_t ticket, display;
};

static void enqueue(struct held_frame *frame, int w, int h, int value, int used, int slot) {
    OK(vkResetFences(g_dev,1,&frame->fence));
    OK(vkResetEvent(g_dev,frame->gate));
    record(frame->command,w,h,CELL_WIDTH,CELL_HEIGHT,value,used,
           frame->gate,(VkDeviceSize)slot*CELL_BYTES);
    VkSubmitInfo si = {.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount=1,.pCommandBuffers=&frame->command};
    OK(vkQueueSubmit(queue,1,&si,frame->fence));
    vkp_effects_input_submitted(frame->command);
    frame->ticket = jsr_pair_claim(frame->command,&frame->display);
}

static void retire(struct held_frame *frame) {
    assert(vkGetFenceStatus(g_dev,frame->fence) == VK_NOT_READY);
    OK(vkSetEvent(g_dev,frame->gate));
    OK(vkWaitForFences(g_dev,1,&frame->fence,VK_TRUE,5000000000ull));
    complete(frame->command,frame->ticket);
}

static void test_pair(VkCommandPool pool, int w, int h, int tsr) {
    struct held_frame held[2] = {0};
    VkCommandBufferAllocateInfo ai = {.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    VkFenceCreateInfo fi = {.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkEventCreateInfo ei = {.sType=VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
    for (int i=0; i<2; ++i) {
        OK(vkAllocateCommandBuffers(g_dev,&ai,&held[i].command));
        OK(vkCreateFence(g_dev,&fi,NULL,&held[i].fence));
        OK(vkCreateEvent(g_dev,&ei,NULL,&held[i].gate));
    }

    const int base = 110;
    int phase_id = 0;
    fg_mode = FGE_FG_NEURON;
    settings("npu",tsr ? "temporal=1" : "temporal=1\ntsr=0");
    /* The accumulator shows the spatial answer, and with it the correction,
     * where nothing has moved for a while. Let this uniform field settle. */
    for (; phase_id<(tsr ? 24 : 8); ++phase_id) {
        phase_at(phase_id,w,h);
        draw(w,h,CELL_WIDTH,CELL_HEIGHT,base,0);
    }
    assert(g_r8.active && g_npu_paired && g_jsr_slots == 9);
    assert(!g_motion_history.valid);
    motion_fresh = motion_reuse = motion_legacy = 0;
    publish_slot(g_npu_delay.pending,1);
    for (int i=0; i<6; ++i) {
        int repeat = !(i&1);
        /* Detail belongs to the four-phase resolve and must not touch the accumulator. */
        if (i == 2) settings("npu",tsr ? "temporal=1\ntemporal_detail=1" : "temporal=1\ntsr=0\ntemporal_detail=1");
        if (i == 4) settings("npu",tsr ? "temporal=1\ntemporal_detail=0" : "temporal=1\ntsr=0\ntemporal_detail=0");
        uint64_t prior = g_npu_out_source;
        int reading = g_npu_out_ready_idx;
        phase_at(phase_id++,w,h);
        enqueue(&held[0],w,h,base,1,0);
        struct jsr_sample next = g_npu_delay.pending;
        assert(held[0].ticket == next.source && held[0].display == prior);
        assert(g_r8_slot == reading && g_r8.reader[reading] == held[0].ticket);
        assert(g_npu_delay.display.locked);

        if (tsr) {
            assert(g_acc_prog.pipe[ACC_MAIN_CELL] && g_acc.c.valid && g_acc.c.head == g_npu_delay.display.head);
        } else {
            assert(g_r8.pipe[(i==2 || i==3) ? 2 : 1]);
            assert(g_motion_history.state == 1 && g_motion_history.valid);
            assert(g_motion_history.head == g_npu_delay.display.head &&
                g_motion_history.frame == g_npu_delay.display.frame);
        }
        const int bank = tsr ? g_acc.c.bank : g_motion_history.bank;
        if (!repeat) phase_at(phase_id++,w,h);
        enqueue(&held[1],w,h,base,repeat,1);
        assert(held[1].ticket == (repeat ? 0 : held[0].ticket + 1));
        assert(held[1].display == (repeat ? prior : next.source));
        assert((tsr ? g_acc.c.bank : g_motion_history.bank) == (repeat ? bank : 1-bank));

        /* The next reply lands while a repeat or a new source is still
         * waiting on its event. Neither command may read the new bytes. */
        retire(&held[0]);
        int detail = !tsr && (i == 2 || i == 3);
        verify_pixels(output,base,prior,detail);
        assert(vkGetFenceStatus(g_dev,held[1].fence) == VK_NOT_READY);
        publish_slot(next,1);
        assert(g_npu_out_ready_idx != reading);
        retire(&held[1]);
        verify_pixels(output + CELL_BYTES,base,repeat ? prior : 0,detail);
        if (!repeat) {
            /* A correction arriving after a miss must stay invisible on pause. */
            draw(w,h,CELL_WIDTH,CELL_HEIGHT,190,0);
            verify_pixels(output,base,0,detail);
            publish_slot(g_npu_delay.pending,1);
        }
    }
    uint64_t last = g_npu_out_source;
    phase_at(phase_id,w,h);
    draw(w,h,CELL_WIDTH,CELL_HEIGHT,base,1);
    verify_pixels(output,base,last,0);
    assert(g_r8.draws == 10 && !g_r8.conflicts);
    assert(!motion_legacy && motion_fresh == !tsr && motion_reuse == (tsr ? 0 : 9));
    for (int i=0; i<2; ++i) {
        vkDestroyFence(g_dev,held[i].fence,NULL);
        vkDestroyEvent(g_dev,held[i].gate,NULL);
    }
    fg_mode = FGE_FG_OFF;
    settings("off","temporal=0");
    draw(128,80,192,120,75,0);
    assert(!g_r8.active && !g_npu_thr_alive);
}

/* Exercise unsupported features and partial allocation failure without
 * asking the driver to allocate unreasonable sizes. */
enum failure { NORMAL, LIMIT, FORMAT, BUFFER, MAPPING, VIEW, POOL, LAYOUT };
static enum failure reject;
static int rejected, texel_calls;

static void VKAPI_CALL low_limit(VkPhysicalDevice dev, VkPhysicalDeviceProperties *props) {
    vkGetPhysicalDeviceProperties(dev,props);
    if (reject == LIMIT) {
        props->limits.maxTexelBufferElements = 65536;
        ++rejected;
    }
}
static void VKAPI_CALL no_r8(VkPhysicalDevice dev, VkFormat fmt, VkFormatProperties2 *props) {
    vkGetPhysicalDeviceFormatProperties2(dev,fmt,props);
    if (reject == FORMAT && fmt == VK_FORMAT_R8_UNORM) {
        props->formatProperties.bufferFeatures &= ~VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT;
        ++rejected;
    }
}
static VkResult VKAPI_CALL fail_buffer(VkDevice dev, const VkBufferCreateInfo *info,
        const VkAllocationCallbacks *alloc, VkBuffer *buffer) {
    if (reject == BUFFER && (info->usage & VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT) &&
        ++texel_calls == 2) {
        /* A failed call need not leave a null handle. Cleanup must ignore it. */
        *buffer = (VkBuffer)(uintptr_t)0xbadd;
        ++rejected;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return vkCreateBuffer(dev,info,alloc,buffer);
}
static VkResult VKAPI_CALL fail_mapping(VkDevice dev, VkDeviceMemory mem,
        VkDeviceSize off, VkDeviceSize size, VkMemoryMapFlags flags, void **ptr) {
    if (reject == MAPPING && mem == g_npu_out_mem[1] && !rejected) {
        ++rejected;
        return VK_ERROR_MEMORY_MAP_FAILED;
    }
    return vkMapMemory(dev,mem,off,size,flags,ptr);
}
static VkResult VKAPI_CALL fail_view(VkDevice dev, const VkBufferViewCreateInfo *info,
        const VkAllocationCallbacks *alloc, VkBufferView *view) {
    if (reject == VIEW && info->buffer == g_npu_out_buf[1]) {
        *view = (VkBufferView)(uintptr_t)0xbadd;
        ++rejected;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return vkCreateBufferView(dev,info,alloc,view);
}
static PFN_vkVoidFunction VKAPI_CALL route_view(VkDevice dev, const char *name) {
    if (!strcmp(name,"vkCreateBufferView")) return (PFN_vkVoidFunction)fail_view;
    return vkGetDeviceProcAddr(dev,name);
}
static VkResult VKAPI_CALL fail_pool(VkDevice dev, const VkDescriptorPoolCreateInfo *info,
        const VkAllocationCallbacks *alloc, VkDescriptorPool *pool) {
    if (reject == POOL && info->poolSizeCount == 1 &&
        info->pPoolSizes[0].type == VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER) {
        *pool = (VkDescriptorPool)(uintptr_t)0xbadd;
        ++rejected;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return vkCreateDescriptorPool(dev,info,alloc,pool);
}
static VkResult VKAPI_CALL fail_layout(VkDevice dev, const VkPipelineLayoutCreateInfo *info,
        const VkAllocationCallbacks *alloc, VkPipelineLayout *layout) {
    if (reject == LAYOUT && g_r8.dsl && info->setLayoutCount == 2 && info->pSetLayouts[1] == g_r8.dsl) {
        *layout = (VkPipelineLayout)(uintptr_t)0xbadd;
        ++rejected;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return vkCreatePipelineLayout(dev,info,alloc,layout);
}

static void run_cells(VkCommandPool pool, int extended) {
    const int w = extended ? 1280 : 960, h = extended ? 720 : 540;
    struct vk_api saved = g_vk;
    g_vk.GetPhysicalDeviceProperties = low_limit;
    g_vk.GetPhysicalDeviceFormatProperties2 = no_r8;
    g_vk.GetDeviceProcAddr = route_view;
    g_vk.CreateDescriptorPool = fail_pool;
    g_vk.CreateBuffer = fail_buffer;
    g_vk.MapMemory = fail_mapping;
    g_vk.CreatePipelineLayout = fail_layout;
    for (reject=NORMAL; reject<=LAYOUT; ++reject) {
        rejected = texel_calls = 0;
        settings("npu","temporal=0");
        draw(w,h,CELL_WIDTH,CELL_HEIGHT,91,0);
        assert(g_r8.active == (reject == NORMAL) && rejected == (reject != NORMAL));
        if (reject != NORMAL) {
            assert(!g_r8.pool && !g_r8.view[0] && !g_r8.view[1]);
        }
        uint64_t source = g_npu_delay.pending.source;
        publish_slot(g_npu_delay.pending,g_r8.active);
        draw(w,h,CELL_WIDTH,CELL_HEIGHT,105,1);
        verify_pixels(output,91,source,0);
        assert((g_r8_slot >= 0) == g_r8.active);
        if (g_r8.active) {
            /* A legacy worker can publish an unfolded image on the same device. */
            source = g_npu_delay.pending.source;
            publish_slot(g_npu_delay.pending,0);
            draw(w,h,CELL_WIDTH,CELL_HEIGHT,119,1);
            verify_pixels(output,105,source,0);
            assert(g_r8_slot < 0 && g_r8.draws == 1);
        }
        settings("off","temporal=0");
        draw(128,80,192,120,75,0);
        assert(!g_r8.active && !g_npu_thr_alive);
    }
    g_vk = saved;
    test_pair(pool,w,h,1);
    test_pair(pool,w,h,0);
    printf("PASS direct cells %dx%d\n",w,h);
}
