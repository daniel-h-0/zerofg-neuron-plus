/* Private offscreen host. Use the real effects chain and Neuron queue, with
 * one or two outstanding sources. No game, SurfaceFlinger or scanout. */
#include "effects_chain.c"
#include "zero_fold.h"
#if defined(ZERO_HTP_DIRECT_R8) && ZERO_HTP_DIRECT_R8 && !JSR_DIRECT_R8
#error "Direct R8 requires a replay overlay built with cell support"
#endif
#include <stdarg.h>
#include <time.h>
void blendp_forget_image(VkImage img){(void)img;}

static VkQueue queue;
static VkCommandBuffer input,output;
static VkFence input_done,output_done;
static VkFence last_input;
static VkCommandPool fold_pool;
static struct zero_fold_slot folds[2];
static struct zero_fold_pass pending_fold;
static int fold_index, fold_submissions, current_submissions;
static uint64_t input_serial, retired_serial;
static int submitted;
static double queued,drain_ms;
static int drains;
static double tick(void){ return jsr_now_ns() * 1e-6; }
#define REQUIRE(expr) do { if(!(expr)){fprintf(stderr,"FAIL: line %d: %s\n",__LINE__,#expr);_Exit(3);} }while(0)
#define OK(expr) do { VkResult res=(expr); if(res!=VK_SUCCESS){fprintf(stderr,"FAIL: line %d: %s = %d\n",__LINE__,#expr,res);_Exit(4);} }while(0)
#include "turnip_trace.h"
void droiddeck_log(const char *tag,const char *fmt,...) {
    va_list args;va_start(args,fmt);fprintf(stderr,"%s ",tag);
    vfprintf(stderr,fmt,args);va_end(args);fputc('\n',stderr);
}
int vkp_completion_unknown(void){return 0;}
int vkp_queue_supported(void){return 1;}
int vkp_pass_can_queue(void){return 1;}
int vkp_framegen_queues(void){return 0;}
int vkp_framegen_lsfg_npu(void){return 0;}
int vkp_framegen_wait_idle(void){
    OK(vkp_effects_source_drain());
    OK(g_vk.DeviceWaitIdle(g_dev));
    submitted=0;retired_serial=input_serial;return 1;
}
uint64_t vkp_queue_mark(void){
    if (!last_input) return 0;
    VkResult r=g_vk.WaitForFences(g_dev,1,&last_input,VK_TRUE,0);
    REQUIRE(r==VK_SUCCESS || r==VK_TIMEOUT);
    return r!=VK_SUCCESS;
}
const char* vkp_gpu_name(void){return "Turnip replay";}
void vkp_queue_settle(void){
    if(!submitted)return;
    double a=tick();
    vkp_framegen_wait_idle();drains++;drain_ms+=tick()-a;
}
static void begin(VkCommandBuffer cmd){
    OK(g_vk.ResetCommandBuffer(cmd,0));
    const VkCommandBufferBeginInfo bi={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    OK(g_vk.BeginCommandBuffer(cmd,&bi));
}
static void finish_barrier(VkCommandBuffer cmd){
    const VkMemoryBarrier mb={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT,.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT};
    g_vk.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                            0,1,&mb,0,NULL,0,NULL);
}
static void submit(VkCommandBuffer cmd,VkFence fence){
    finish_barrier(cmd);
    OK(g_vk.EndCommandBuffer(cmd));
    OK(g_vk.ResetFences(g_dev,1,&fence));
    VkSubmitInfo si={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};
    OK(g_vk.QueueSubmit(queue,1,&si,fence));
}
VkCommandBuffer vkp_pass_fold(VkCommandBuffer cmd){
    REQUIRE(cmd==input && !pending_fold.tail);
    return zero_fold_begin(g_dev,fold_pool,&folds[fold_index],input_done,&pending_fold,cmd);
}
VkFence vkp_pass_fold_now(VkCommandBuffer tail,void (*motion)(VkCommandBuffer)){
    REQUIRE(tail && tail==pending_fold.tail && input==pending_fold.first);
    OK(zero_fold_kick(g_dev,queue,fold_pool,&folds[fold_index],&pending_fold,&submitted,motion));
    ++current_submissions;
    return pending_fold.ready;
}
int vkp_pass_wait_source(VkCommandBuffer tail,VkSemaphore sem,uint64_t value,uint64_t *reader){
    if(!reader || *reader>retired_serial)return 0;
    return zero_fold_wait(&pending_fold,tail,sem,value,input_serial+1,reader);
}
VkFence vkp_pass_queue_neuron(VkFence *fold){
    VkCommandBuffer first=pending_fold.tail ? pending_fold.first : input;
    trace_end(input,4*input_serial);
    *fold=VK_NULL_HANDLE;
    if(pending_fold.tail){
        REQUIRE(input==pending_fold.tail);
        finish_barrier(input);
        OK(zero_fold_submit(g_dev,queue,&pending_fold,input_done,&submitted));
        if (!pending_fold.sent) *fold=pending_fold.ready;
        ++fold_submissions;
        pending_fold=(struct zero_fold_pass){0};
    }else submit(input,input_done);
    vkp_effects_input_submitted(first);
    ++input_serial;
    last_input=input_done;submitted=1;queued=tick();return input_done;
}
static void transfer(VkCommandBuffer cmd,VkImage img,VkImageLayout old,VkImageLayout next){
    barrier(cmd,img,old,next,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            old==VK_IMAGE_LAYOUT_UNDEFINED?0:VK_ACCESS_MEMORY_WRITE_BIT|VK_ACCESS_MEMORY_READ_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT);
}
/* Keep the selected samples in separate readback slots until both workers
 * have finished. Writing to UFS mid-loop would disturb the input schedule. */
enum { SEQ_START=12, SEQ_LENGTH=12 };
static int sample_index(int frame,int sequence) {
    int index=frame-(sequence?SEQ_START:15);
    return index>=0 && index<(sequence?SEQ_LENGTH:1) ? index : -1;
}
static void sample_file(const char *name,const unsigned char *ptr,size_t count,size_t bytes){
    FILE *fp=fopen(name,"wb");REQUIRE(fp);
    REQUIRE(fwrite(ptr,bytes,count,fp)==count);
    REQUIRE(fclose(fp)==0);
}
/* The legacy 60j fixture is timing only. For pair=...j use an input
 * actually rendered with the matching RGSS4 sequence, starting at zero. */
static void publish(int fd, int i,int width,int height){
    static struct jitter_shm_state s={.magic=JITTER_SHM_MAGIC,.version=JITTER_SHM_VERSION,
        .flags=JITTER_SHM_FLAG_ACTIVE,.mode=2,.pattern=1,.game_pid=1};
    s.target_w=width; s.target_h=height;
    const int x[]={-2,6,-6,2}, y[]={-6,-2,2,6};
    s.seq_begin=s.seq_end=2*(i+1);
    s.head_frame_idx=i;
    s.slots[i%JITTER_SHM_RING]=(struct jitter_shm_slot){i,jsr_now_ns(),i%4,4,x[i%4],y[i%4],1,80};
    REQUIRE(pwrite(fd,&s,sizeof(s),0)==sizeof(s));
}
struct result {
    double start,submit,drain,due;
    int used,locked;
    unsigned long long source,residual,display;
    int async_slot;
};
int compositor_replay(const char *driver,int frames,int runs,const char*profile,int width,int height,int sequence,
                      int oh,int pair){
    const double opened=tick();
    const int ow=oh*16/9, mult=pair?pair:2;
    const unsigned side=zsr_side(width,height,ow,oh);
    REQUIRE(side);
    const int continuous=side==ZSR_FEATURES;
    const int direct=!strncmp(profile,"sr",2), single_htp=!strncmp(profile,"srnpu",5);
    const int grid=!strncmp(profile,"lite",4) || !strncmp(profile,"srlite",6) || !strncmp(profile,"srfull",6);
    const int htp=single_htp || !strncmp(profile,"npu",3);
    const int knots=pair && !strncmp(profile,"npuknots",8);
    const int packed=htp && continuous && !knots;
    const int extended=grid || packed;
    const int limited=!strncmp(profile,"srlimited",9);
    const int paced=pair || strstr(profile,"60")!=NULL, pipeline=!direct && (paced || strstr(profile,"queue"));
    const int jitter=pair ? profile[strlen(profile)-1]=='j' : strstr(profile,"60j")!=NULL;
    const int ledger=jitter?open("ledger.bin",O_WRONLY):-1;
    REQUIRE(!jitter || ledger>=0);
    REQUIRE(!vk_loader_open(driver,"libvulkan_freedreno.so",driver));
    VkInstance instance;
    VkApplicationInfo app={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .apiVersion=VK_API_VERSION_1_2,.pApplicationName="Zero replay"};
    VkInstanceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app};
    OK(g_vk.CreateInstance(&ci,NULL,&instance));vk_loader_load_instance(instance);
    uint32_t count=1;
    VkPhysicalDevice pd;
    OK(g_vk.EnumeratePhysicalDevices(instance,&count,&pd));REQUIRE(count==1);
    VkPhysicalDeviceDriverProperties dp={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 props={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,.pNext=&dp};
    g_vk.GetPhysicalDeviceProperties2(pd,&props);
    printf("driver=%d name=%s info=%s gpu=%s\n",dp.driverID,dp.driverName,dp.driverInfo,props.properties.deviceName);
    REQUIRE(dp.driverID==VK_DRIVER_ID_MESA_TURNIP);
    float priority=1;
    VkDeviceQueueCreateInfo qi={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=0,
        .queueCount=1,.pQueuePriorities=&priority};
    const char *extensions[]={"VK_KHR_external_memory_fd","VK_EXT_external_memory_dma_buf",
        "VK_EXT_image_drm_format_modifier","VK_EXT_queue_family_foreign"};
    VkPhysicalDeviceFeatures2 features = {.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    if(extended) {
        PFN_vkGetPhysicalDeviceFeatures2 query=(PFN_vkGetPhysicalDeviceFeatures2)
            vk_loader_gipa()(instance,"vkGetPhysicalDeviceFeatures2");
        VkPhysicalDeviceFeatures2 supported={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        REQUIRE(query);
        query(pd,&supported);
        REQUIRE(supported.features.shaderStorageImageExtendedFormats);
        features.features.shaderStorageImageExtendedFormats=VK_TRUE;
    }
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,
        .pQueueCreateInfos=&qi,.enabledExtensionCount=4,.ppEnabledExtensionNames=extensions,
        .pNext=extended ? &features : NULL};
    jsr_poll_conf();
    if(pair){
        REQUIRE(g_jsr_cfg.enable && !!g_jsr_cfg.npu_knots==knots && !g_jsr_cfg.npu_sync && g_jsr_cfg.tsr);
        REQUIRE(!knots || (htp && !g_jsr_cfg.same_source && !g_jsr_cfg.async_source));
        REQUIRE(g_jsr_cfg.temporal==jitter && g_jsr_cfg.grid_mode==(htp?JSR_GRID_NPU:JSR_GRID_ANY));
    }
    const int timeline=g_jsr_cfg.async_source;
    REQUIRE(!timeline || (g_jsr_cfg.same_source && g_jsr_cfg.early_fold && !strncmp(profile,"npu",3)));
    VkPhysicalDeviceVulkan12Features v12={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    struct zero_fold_features optional;
    if(timeline){
        features.pNext=&v12;
        PFN_vkGetPhysicalDeviceFeatures2 query=(PFN_vkGetPhysicalDeviceFeatures2)
            vk_loader_gipa()(instance,"vkGetPhysicalDeviceFeatures2");
        if(zero_fold_timeline(&optional,&features,pd,g_vk.GetPhysicalDeviceProperties,query))
            di.pNext=&optional.root;
        features.pNext=NULL;
    }
    VkDevice device;
    VkResult rc=g_vk.CreateDevice(pd,&di,NULL,&device);
    if(rc!=VK_SUCCESS && di.pNext==&optional.root){
        /* Retain the packed decoder if only the timeline was refused. */
        di.pNext=extended ? &features : NULL;
        rc=g_vk.CreateDevice(pd,&di,NULL,&device);
    }
    OK(rc);vk_loader_load_device(device);
    if(pair) trace_open(instance,pd,device,props.properties.limits.timestampPeriod,runs+PAIR_WARM);
    g_vk.GetDeviceQueue(device,0,0,&queue);
    VkPhysicalDeviceMemoryProperties mp;
    g_vk.GetPhysicalDeviceMemoryProperties(pd,&mp);
    vkp_effects_bind_device(device,pd,&mp);
    vkp_effects_device_features(di.pNext);
    VkCommandPool pool;
    VkCommandPoolCreateInfo pc={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,.queueFamilyIndex=0};
    OK(g_vk.CreateCommandPool(device,&pc,NULL,&pool));
    fold_pool=pool;
    VkCommandBufferAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    VkCommandBuffer commands[2];
    VkFence fences[2];
    OK(g_vk.AllocateCommandBuffers(device,&ai,&output));
    VkFenceCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,.flags=VK_FENCE_CREATE_SIGNALED_BIT};
    for(int k=0;k<2;k++){
        OK(g_vk.AllocateCommandBuffers(device,&ai,&commands[k]));
        OK(g_vk.CreateFence(device,&fi,NULL,&fences[k]));
    }
    OK(g_vk.CreateFence(device,&fi,NULL,&output_done));
    fge_neuron_device_ready(vk_loader_gipa(),instance,pd,device,queue,0);
    fge_neuron_poll_conf();
    if(direct) REQUIRE(fge_neuron_conf_mode()==FGE_FG_OFF);
    else {
        REQUIRE(fge_neuron_conf_mode()==FGE_FG_NEURON && fge_neuron_start());
        fge_neuron_configure(mult,120);
        /* Benchmark steady-state work from the first queued source. DD
         * presents real frames during startup instead of waiting here. */
        const double limit = tick() + 5000.0;
        do {
            REQUIRE(fge_neuron_prepare(ow,oh,FX_FORMAT));
            const int state = fge_neuron_session_state();
            if (state == FGE_NEURON_READY) break;
            REQUIRE(state == FGE_NEURON_OPENING && tick() < limit);
            usleep(1000);
        } while (1);
    }
    struct jsr_img scene={0},mid[3]={0};
    VkImage images[3]={0};
    const int usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    REQUIRE(!jsr_img_create(&scene,width,height,FX_FORMAT,usage));
    for(int z=0;z<mult-1;z++){
        REQUIRE(!jsr_img_create(&mid[z],ow,oh,FX_FORMAT,usage));
        images[z]=mid[z].img;
    }
    VkBuffer upload,readback;
    VkDeviceMemory um,rm;
    const size_t bytes=width*height*4, large=ow*oh*4;
    uint8_t *src=host_buffer(frames*bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,&upload,&um);
    const size_t samples=sequence?SEQ_LENGTH:1;
    const size_t stride=(1+samples)*large;
    unsigned captured=0, corrected=0, sampled_phases=mult-1;
    uint8_t *dst=host_buffer((direct?1:mult)*stride,VK_BUFFER_USAGE_TRANSFER_DST_BIT,&readback,&rm);
    REQUIRE(src && dst);
    for(int k=0;k<frames;k++){
        char name[48];snprintf(name,sizeof(name),"in_%02d.rgba",k);
        FILE *fp=fopen(name,"rb");REQUIRE(fp);
        REQUIRE(fread(src+k*bytes,1,bytes,fp)==bytes && fgetc(fp)==EOF);fclose(fp);
    }
    vkp_effects_sync();
    printf("profile=%s frames=%d paced=%d depth=%d phase_fixture=%d\n",profile,frames,paced,1+pipeline,jitter);
    printf("i,record_ms,worker_ms,output_ms,total_ms,drain_ms,grid,source,residual,display,interval_ms,from_due_ms,locked\n");
    jsr_poll_conf();
    const int same=g_jsr_cfg.same_source;
    const int paired_htp=!strncmp(profile,"npu",3);
    REQUIRE(!same || (g_jsr_cfg.early_fold && paired_htp));
    const int source_lag=single_htp || (paired_htp && !same);
    const int warm=PAIR_WARM;
    if(pair) printf("paced_pair=%d warm=%d cold_ms=%.4f early=%d same=%d parallel=%d\n",
                    mult,warm,tick()-opened,g_jsr_cfg.early_fold,same,timeline);
    unsigned long long applied=0;
    struct result records[2]={0};
    double epoch=0,last=0;
    for(int i=0;i<runs+warm+pipeline;i++){
        VkBufferImageCopy cp={.bufferOffset=(i%frames)*bytes,
            .imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.imageExtent={width,height,1}};
        if(i<runs+warm){
        REQUIRE(!pending_fold.tail);
        fold_index=i&1;
        input=commands[i&1];input_done=fences[i&1];
        /* Rebase overdue startup work only. An unconditional reset would feed
         * two inputs almost at once and drop a usable correction. */
        const double now=tick();
        if(!i) epoch=now;
        double due=paced ? epoch+i*(1000.*mult/120.) : now;
        if(paced && i<warm && now>due){epoch+=now-due;due=now;}
        double wait=due-tick();
        if(wait>0)usleep((useconds_t)(wait*1000));
        if(jitter)publish(ledger,i,width,height);
        int rw=0,rh=0;
        drain_ms=queued=0;
        uint64_t prior=g_jsr_frames_grid,locks=g_jsr_frames_locked;
        double start=tick();
        begin(input);
        trace_begin(input,4*i);
        vkp_effects_input_begin(input,!direct);
        transfer(input,scene.img,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        g_vk.CmdCopyBufferToImage(input,upload,scene.img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&cp);
        VkImage resolved=vkp_effects_run(input,scene.img,width,height,ow,oh,&rw,&rh);
        if(pending_fold.tail)input=pending_fold.tail;
        REQUIRE(resolved && rw==ow && rh==oh && g_jsr_frames_run==(uint64_t)i+1);
        if(!i && pair && !htp && !jitter){
            /* An unshifted GPU source is sampled in place. The
             * paired path still feeds that resolve to Neuron+. */
            REQUIRE(g_zsr.out && !g_jsr_slots && !g_res_img.img && !g_fold_pipe);
        } else if(!i) {
            REQUIRE(g_jsr_slots==jsr_history_slots(jitter,htp));
            REQUIRE(g_spatial_pipe && !g_detail_pipe);
            REQUIRE(!!g_grid_first_pipe==extended && !!g_grid_ubo_buf==extended);
            REQUIRE(!!g_hd15_pipe==(grid && side==3) && !!g_hd20_pipe==(grid && side==4));
            REQUIRE(!!g_hd_cont_pipe==(grid && continuous) && !!g_hd_q8_pipe==packed);
            REQUIRE(!!g_grid_fb[0]==grid && !!g_grid_fb[1]==grid && !!g_q8_img.img==(packed||knots));
            REQUIRE(!g_q8_img.img || (g_q8_img.w==(knots ? width : 2*width) && g_q8_img.h==height));
            REQUIRE(!!g_fold_pipe==htp && g_res_img.w==((grid||htp)&&!knots ? ow : 1));
            REQUIRE(!limited || (g_grid_state < 0 && !g_grid_extended));
        }
        if(!direct){
            transfer(input,resolved,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
            fge_neuron_frame(input,resolved,mult-1,NULL,NULL,mult-1,i+1);
            REQUIRE(queued>0);
        }
        uint64_t shown=g_npu_delay.display.source;
        const int used=same ? !g_async_draw && shown && g_npu_uploaded==shown : g_jsr_frames_grid>prior;
        const int locked=g_jsr_frames_locked>locks;
        const int sample=sample_index(i-single_htp,sequence);
        if(i>=warm || (sequence && sample_index(i-source_lag,sequence)>=0)){
            REQUIRE(locked==jitter);
            if(pair){
                REQUIRE(!jitter || g_acc_prog.pipe[htp && !knots ? ACC_MAIN : ACC_MAIN_ANY]);
                REQUIRE(!knots || (g_npu_paired && g_npu_knot_pct>=0 && !g_async.alive));
                REQUIRE(htp || used);
            } else {
                REQUIRE(!!g_jsr_pipe==jitter && !!g_mot_pipe==jitter && !!g_cam_pipe==jitter);
                REQUIRE(!!g_detail_pipe==(jitter && g_jsr_cfg.temporal_detail));
            }
            if(g_npu_paired || single_htp){
                REQUIRE(same==g_npu_same);
                REQUIRE(shown+source_lag==g_npu_source && (!used || shown==g_npu_uploaded));
                if(jitter)REQUIRE(g_npu_delay.display.frame==(uint64_t)(i-source_lag) &&
                    g_npu_delay.display.phase==(uint32_t)((i-source_lag)%4));
            }
        }
        if(direct) {
            cp.bufferOffset=(sample+1)*large;
            cp.imageExtent=(VkExtent3D){ow,oh,1};
            g_vk.CmdCopyImageToBuffer(input,resolved,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&cp);
            submit(input,input_done);
            vkp_effects_input_submitted(input);
            submitted=1;
            queued=tick();
            OK(g_vk.WaitForFences(device,1,&input_done,VK_TRUE,1000000000ull));
            vkp_effects_input_complete(input);
            double finish=tick();
            if(sample>=0) {
                captured |= 1u<<sample;
                corrected |= (unsigned)used<<sample;
            }
            if(i==15+single_htp)
                printf("sample=%d grid=%d locked=%d\n",15%frames,used,locked);
            if(i>=warm) {
                applied+=used;
                printf("%d,%.4f,0,%.4f,%.4f,%.4f,%d,%llu,%llu,%llu,%.4f,%.4f,%d\n",i-warm,
                       queued-start,finish-queued,finish-start,drain_ms,used,
                       (unsigned long long)g_npu_source,(unsigned long long)(used?g_npu_uploaded:0),
                       (unsigned long long)shown,finish-last,finish-due,locked);
            }
            last=finish;
            continue;
        }
        const uint64_t incoming=pair && !htp ? (uint64_t)i+1 : g_npu_source;
        if(pair && !htp) shown=incoming;
        records[i&1]=(struct result){start,queued,drain_ms,due,used,locked,incoming,
                                       used && htp?g_npu_uploaded:0,shown,g_async_draw?g_async_slot:-1};
        if(pipeline && !i) continue;
        }
        const int k=i-pipeline;
        struct result r=records[k&1];
        begin(output);
        trace_begin(output,4*k+2);
        for(int z=0;z<mult-1;z++) transfer(output,images[z],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL);
        VkImage real=0;
        uint32_t out_w=0,out_h=0;
        uint32_t n=fge_neuron_queue_out(output,images,NULL,mult-1,&real,&out_w,&out_h);
        REQUIRE(real && out_w==ow && out_h==oh && n<mult && (pair || k<warm || n==1));
        /* Cache state and the first pipeline build can change admission
         * during warm-up. Compare the final measured source instead. */
        const int sample=pair ? (k==runs+warm-1 ? 0 : -1) : sample_index(k-source_lag,sequence);
        double done=tick();
        cp.imageExtent=(VkExtent3D){ow,oh,1};
        for(unsigned z=0;z<=n;z++){
            cp.bufferOffset=z*stride+(sample+1)*large;
            VkImage img=z?images[z-1]:real;
            transfer(output,img,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            g_vk.CmdCopyImageToBuffer(output,img,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&cp);
            transfer(output,img,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
        }
        trace_end(output,4*k+2);
        submit(output,output_done);
        OK(g_vk.WaitForFences(device,1,&output_done,VK_TRUE,1000000000ull));
        double finish=tick();
        retired_serial=(uint64_t)k+1;
        if(pair){
            REQUIRE(trace.retired==k+1 && pairs[k].generated==n);
            pairs[k].input=r.source;
            pairs[k].shown=r.display;
            pairs[k].due_ms=r.due-opened;
            pairs[k].start_ms=r.start-opened;
            pairs[k].finish_ms=finish-opened;
        }
        if(r.async_slot>=0){
            REQUIRE(timeline && r.source==r.display);
            pthread_mutex_lock(&g_npu_mu);
            const struct jsr_source_buffer *slot=&g_async.slot[r.async_slot];
            REQUIRE(slot->source==r.source && slot->reader==retired_serial && !g_async.fault);
            r.used=slot->applied;
            r.residual=r.used?slot->source:0;
            pthread_mutex_unlock(&g_npu_mu);
        }
        if(sample>=0){
            REQUIRE(pair || n==mult-1);
            sampled_phases=n;
            captured |= 1u<<sample;
            corrected |= (unsigned)r.used<<sample;
        }
        if(pair && sample>=0)
            printf("retained=%d source=%llu grid=%d locked=%d generated=%u\n",
                   (k-source_lag)%frames,r.display,r.used,r.locked,n);
        if(!pair && k==15+source_lag)
            printf("sample=%d grid=%d locked=%d\n",15%frames,r.used,r.locked);
        if(k>=warm){
            applied+=r.used;
            printf("%d,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%llu,%llu,%llu,%.4f,%.4f,%d\n",k-warm,
                   r.submit-r.start,done-r.submit,finish-done,finish-r.start,r.drain,r.used,
                   r.source,r.residual,r.display,finish-last,finish-r.due,r.locked);
        }
        last=finish;
    }
    if(ledger>=0)close(ledger);
    REQUIRE(!pending_fold.tail);
    REQUIRE(!fold_submissions || (g_jsr_cfg.early_fold && g_npu_paired && !direct));
    REQUIRE(same ? current_submissions>0 && current_submissions==fold_submissions : !current_submissions);
    if(same) printf("same_source requested=1 submitted=%d\n",current_submissions);
    if(timeline){
        OK(vkp_effects_source_drain());
        jsr_source_collect();
        REQUIRE(!g_async.fault && g_async.issued==g_async.applied+g_async.missed &&
                g_async.issued<=(uint64_t)current_submissions);
        printf("async_source requested=1 enabled=%d submitted=%llu applied=%llu missed=%llu\n",
               g_async.alive,(unsigned long long)g_async.issued,(unsigned long long)g_async.applied,
               (unsigned long long)g_async.missed);
    }
    if(packed || knots){
        /* Include warmup. Distinguish slow responses from a worker that
         * never served the requested feature geometry. */
        pthread_mutex_lock(&g_npu_mu);
        const uint64_t completed=g_npu_frames_ok;
        pthread_mutex_unlock(&g_npu_mu);
        printf("%s_completed=%llu\n",knots?"knots":"packed",(unsigned long long)completed);
        REQUIRE(completed && completed>=applied && completed<=(uint64_t)warm+runs);
    }
    printf("early_fold requested=%d submitted=%d\n",g_jsr_cfg.early_fold,fold_submissions);
    printf("input=%dx%d output=%dx%d temporal_detail=%d%s\n",
           width,height,ow,oh,!!g_detail_pipe,continuous?" continuous=1":"");
    printf("grid=%llu drains=%d skips_including_warmup=%llu\n",applied,drains,(unsigned long long)g_npu_skips);
    printf("probe_done=%d clean_votes=%d low_votes=%d\n",g_verify.verdict!=JSR_VERIFY_NONE,g_verify.ok,g_verify.low);
    REQUIRE(captured==(1u<<samples)-1);
    if(sequence) printf("sequence=%zu first=%d grid_bits=%u\n",samples,SEQ_START,corrected);
    sample_file("real.rgba",dst+large,samples,large);
    const char *midfiles[]={"mid.rgba","mid2.rgba","mid3.rgba"};
    if(!direct) for(unsigned z=1;z<=sampled_phases;z++)
        sample_file(midfiles[z-1],dst+z*stride+large,samples,large);
    if(!direct)fge_neuron_stop();
    jsr_img_destroy(&scene);
    for(int z=0;z<mult-1;z++) jsr_img_destroy(&mid[z]);
    g_vk.UnmapMemory(device,um);g_vk.UnmapMemory(device,rm);
    g_vk.DestroyBuffer(device,upload,NULL);g_vk.DestroyBuffer(device,readback,NULL);
    g_vk.FreeMemory(device,um,NULL);g_vk.FreeMemory(device,rm,NULL);
    vkp_effects_destroy();fge_neuron_device_lost();
    if(pair) trace_close(device);
    for(int k=0;k<2;k++)zero_fold_destroy(device,&folds[k]);
    for(int k=0;k<2;k++)g_vk.DestroyFence(device,fences[k],NULL);
    g_vk.DestroyFence(device,output_done,NULL);
    g_vk.DestroyCommandPool(device,pool,NULL);
    g_vk.DestroyDevice(device,NULL);g_vk.DestroyInstance(instance,NULL);
    return 0;
}
