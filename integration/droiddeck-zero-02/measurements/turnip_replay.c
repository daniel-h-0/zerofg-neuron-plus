/* Private offscreen host. Use the real effects chain and Neuron queue, with
 * one or two outstanding sources. No game, SurfaceFlinger or scanout. */
#include "effects_chain.c"
#include <stdarg.h>
#include <time.h>
void blendp_forget_image(VkImage img){(void)img;}

static VkQueue queue;
static VkCommandBuffer input,output;
static VkFence input_done,output_done;
static VkFence last_input;
static int submitted;
static double queued,drain_ms;
static int drains;
static double tick(void){ return jsr_now_ns() * 1e-6; }
#define REQUIRE(expr) do { if(!(expr)){fprintf(stderr,"FAIL: line %d: %s\n",__LINE__,#expr);_Exit(3);} }while(0)
#define OK(expr) do { VkResult res=(expr); if(res!=VK_SUCCESS){fprintf(stderr,"FAIL: line %d: %s = %d\n",__LINE__,#expr,res);_Exit(4);} }while(0)
void droiddeck_log(const char *tag,const char *fmt,...) {
    va_list args;va_start(args,fmt);fprintf(stderr,"%s ",tag);
    vfprintf(stderr,fmt,args);va_end(args);fputc('\n',stderr);
}
int vkp_completion_unknown(void){return 0;}
int vkp_queue_supported(void){return 1;}
int vkp_pass_can_queue(void){return 1;}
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
    OK(g_vk.DeviceWaitIdle(g_dev));drains++;drain_ms+=tick()-a;submitted=0;
}
static void begin(VkCommandBuffer cmd){
    OK(g_vk.ResetCommandBuffer(cmd,0));
    const VkCommandBufferBeginInfo bi={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    OK(g_vk.BeginCommandBuffer(cmd,&bi));
}
static void submit(VkCommandBuffer cmd,VkFence fence){
    const VkMemoryBarrier mb={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT,.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT};
    g_vk.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                            0,1,&mb,0,NULL,0,NULL);
    OK(g_vk.EndCommandBuffer(cmd));
    OK(g_vk.ResetFences(g_dev,1,&fence));
    VkSubmitInfo si={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};
    OK(g_vk.QueueSubmit(queue,1,&si,fence));
}
VkFence vkp_pass_queue(void){submit(input,input_done);last_input=input_done;submitted=1;queued=tick();return input_done;}
static void transfer(VkCommandBuffer cmd,VkImage img,VkImageLayout old,VkImageLayout next){
    barrier(cmd,img,old,next,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            old==VK_IMAGE_LAYOUT_UNDEFINED?0:VK_ACCESS_MEMORY_WRITE_BIT|VK_ACCESS_MEMORY_READ_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT);
}
static void sample_file(const char *name,const unsigned char *ptr){
    FILE *fp=fopen(name,"wb");REQUIRE(fp);
    REQUIRE(fwrite(ptr,4,1920*1080,fp)==1920*1080);
    REQUIRE(fclose(fp)==0);
}
/* A timing-only sideband fixture. The video itself has no injected jitter. */
static void publish(int fd, int i){
    static struct jitter_shm_state s={.magic=JITTER_SHM_MAGIC,.version=JITTER_SHM_VERSION,
        .flags=JITTER_SHM_FLAG_ACTIVE,.mode=2,.pattern=1,.target_w=1280,.target_h=720,.game_pid=1};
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
};
int compositor_replay(const char *driver,int frames,int runs,const char*profile){
    const int paced=strstr(profile,"60")!=NULL, pipeline=paced || strstr(profile,"queue");
    const int jitter=strstr(profile,"60j")!=NULL;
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
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,
        .pQueueCreateInfos=&qi,.enabledExtensionCount=4,.ppEnabledExtensionNames=extensions};
    VkDevice device;
    OK(g_vk.CreateDevice(pd,&di,NULL,&device));vk_loader_load_device(device);
    g_vk.GetDeviceQueue(device,0,0,&queue);
    VkPhysicalDeviceMemoryProperties mp;
    g_vk.GetPhysicalDeviceMemoryProperties(pd,&mp);
    vkp_effects_bind_device(device,pd,&mp);
    VkCommandPool pool;
    VkCommandPoolCreateInfo pc={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,.queueFamilyIndex=0};
    OK(g_vk.CreateCommandPool(device,&pc,NULL,&pool));
    VkCommandBufferAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    VkCommandBuffer commands[2];
    VkFence fences[2];
    OK(g_vk.AllocateCommandBuffers(device,&ai,&output));
    VkFenceCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    for(int k=0;k<2;k++){
        OK(g_vk.AllocateCommandBuffers(device,&ai,&commands[k]));
        OK(g_vk.CreateFence(device,&fi,NULL,&fences[k]));
    }
    OK(g_vk.CreateFence(device,&fi,NULL,&output_done));
    fge_neuron_device_ready(vk_loader_gipa(),instance,pd,device,queue,0);
    fge_neuron_poll_conf();
    REQUIRE(fge_neuron_conf_mode()==FGE_FG_NEURON && fge_neuron_start());
    fge_neuron_configure(2,120);
    REQUIRE(fge_neuron_prepare(1920,1080,FX_FORMAT));
    struct jsr_img scene={0},mid={0};
    const int usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    REQUIRE(!jsr_img_create(&scene,1280,720,FX_FORMAT,usage));
    REQUIRE(!jsr_img_create(&mid,1920,1080,FX_FORMAT,usage));
    VkBuffer upload,readback;
    VkDeviceMemory um,rm;
    const size_t bytes=1280*720*4, large=1920*1080*4;
    uint8_t *src=host_buffer(frames*bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,&upload,&um);
    uint8_t *dst=host_buffer(2*large,VK_BUFFER_USAGE_TRANSFER_DST_BIT,&readback,&rm);
    REQUIRE(src && dst);
    for(int k=0;k<frames;k++){
        char name[48];snprintf(name,sizeof(name),"in_%02d.rgba",k);
        FILE *fp=fopen(name,"rb");REQUIRE(fp);
        REQUIRE(fread(src+k*bytes,1,bytes,fp)==bytes && fgetc(fp)==EOF);fclose(fp);
    }
    vkp_effects_sync();
    printf("profile=%s frames=%d paced=%d depth=%d phase_fixture=%d\n",profile,frames,paced,1+pipeline,jitter);
    printf("i,record_ms,worker_ms,output_ms,total_ms,drain_ms,grid,source,residual,display,interval_ms,from_due_ms,locked\n");
    const int warm=32;
    unsigned long long applied=0;
    struct result records[2]={0};
    double epoch=0,last=0;
    for(int i=0;i<runs+warm+pipeline;i++){
        VkBufferImageCopy cp={.bufferOffset=(i%frames)*bytes,
            .imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.imageExtent={1280,720,1}};
        if(i<runs+warm){
        input=commands[i&1];input_done=fences[i&1];
        if(i==5 || i==warm-8) epoch=tick();
        double due=epoch && paced ? epoch+(i-(i<warm-8?5:warm-8))*(1000./60) : tick();
        double wait=due-tick();
        if(wait>0)usleep((useconds_t)(wait*1000));
        if(jitter)publish(ledger,i);
        int rw=0,rh=0;
        drain_ms=queued=0;
        uint64_t prior=g_jsr_frames_grid,locks=g_jsr_frames_locked;
        double start=tick();
        begin(input);
        transfer(input,scene.img,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        g_vk.CmdCopyBufferToImage(input,upload,scene.img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&cp);
        VkImage resolved=vkp_effects_run(input,scene.img,1280,720,1920,1080,&rw,&rh);
        REQUIRE(resolved && rw==1920 && rh==1080 && g_jsr_frames_run==(uint64_t)i+1);
        transfer(input,resolved,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
        fge_neuron_frame(input,resolved,1,NULL,NULL,1,i+1);
        REQUIRE(queued>0);
        const int used=g_jsr_frames_grid>prior, locked=g_jsr_frames_locked>locks;
        uint64_t shown=g_npu_delay.display.source;
        if(i>=warm){
            REQUIRE(locked==jitter);
            if(g_npu_paired){
                REQUIRE(shown+1==g_npu_source && (!used || shown==g_npu_uploaded));
                if(jitter)REQUIRE(g_npu_delay.display.frame==(uint64_t)(i-1) &&
                    g_npu_delay.display.phase==(uint32_t)((i-1)%4));
            }
        }
        records[i&1]=(struct result){start,queued,drain_ms,due,used,locked,g_npu_source,
                                       used?g_npu_uploaded:0,shown};
        if(pipeline && !i) continue;
        }
        const int k=i-pipeline;
        const struct result r=records[k&1];
        begin(output);
        transfer(output,mid.img,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL);
        VkImage real=0;
        uint32_t width=0,height=0;
        uint32_t n=fge_neuron_queue_out(output,&mid.img,NULL,1,&real,&width,&height);
        REQUIRE(real && width==1920 && height==1080 && (k<warm || n==1));
        double done=tick();
        cp.imageExtent=(VkExtent3D){1920,1080,1};
        for(int z=0;z<=!!n;z++){
            cp.bufferOffset=z*large;
            VkImage img=z?mid.img:real;
            transfer(output,img,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            g_vk.CmdCopyImageToBuffer(output,img,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&cp);
            transfer(output,img,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
        }
        submit(output,output_done);
        OK(g_vk.WaitForFences(device,1,&output_done,VK_TRUE,1000000000ull));
        double finish=tick();
        if(k==15+g_npu_paired){
            REQUIRE(n==1);
            printf("sample=%d grid=%d locked=%d\n",15%frames,r.used,r.locked);
            sample_file("real.rgba",dst);sample_file("mid.rgba",dst+large);
        }
        if(k>=warm){
            applied+=r.used;
            printf("%d,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%llu,%llu,%llu,%.4f,%.4f,%d\n",k-warm,
                   r.submit-r.start,done-r.submit,finish-done,finish-r.start,r.drain,r.used,
                   r.source,r.residual,r.display,finish-last,finish-r.due,r.locked);
        }
        last=finish;
    }
    if(ledger>=0)close(ledger);
    printf("grid=%llu drains=%d skips_including_warmup=%llu\n",applied,drains,(unsigned long long)g_npu_skips);
    printf("probe_done=%d clean_votes=%d low_votes=%d\n",g_probe_done,g_probe_ok_cnt,g_probe_low_cnt);
    fge_neuron_stop();
    jsr_img_destroy(&scene);jsr_img_destroy(&mid);
    g_vk.UnmapMemory(device,um);g_vk.UnmapMemory(device,rm);
    g_vk.DestroyBuffer(device,upload,NULL);g_vk.DestroyBuffer(device,readback,NULL);
    g_vk.FreeMemory(device,um,NULL);g_vk.FreeMemory(device,rm,NULL);
    vkp_effects_destroy();fge_neuron_device_lost();
    for(int k=0;k<2;k++)g_vk.DestroyFence(device,fences[k],NULL);
    g_vk.DestroyFence(device,output_done,NULL);
    g_vk.DestroyCommandPool(device,pool,NULL);
    g_vk.DestroyDevice(device,NULL);g_vk.DestroyInstance(instance,NULL);
    return 0;
}
