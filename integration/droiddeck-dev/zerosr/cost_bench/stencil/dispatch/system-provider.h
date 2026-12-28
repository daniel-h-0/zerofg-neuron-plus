enum { JSR_CACHE_SYSTEM = 2 };
static int jsr_pipeline_policy(const char *v) {
    return !strcmp(v, "system") ? JSR_CACHE_SYSTEM : !strcmp(v, "1");
}

static struct jsr_pipeline_store g_jsr_pipelines;
#ifdef DD_ZERO_PRIVATE
static char g_jsr_cache_root[] = ZERO_ROOT;
#else
static char g_jsr_cache_root[] = "cache";
#endif
/* Keep the system-only FG cache separate from the existing all-driver
 * cache. No SR pipeline or unqualified driver borrows this handle. */
static struct jsr_pipeline_store g_jsr_system_pipelines;
static int g_jsr_system_checked;
#define JSR_SYSTEM_FOLDER "zerofg-system-v1"
static char g_jsr_system_root[sizeof(g_jsr_cache_root) + sizeof("/" JSR_SYSTEM_FOLDER)];

static void jsr_pipeline_root(void) {
    /* Strip the trailing slash so O_NOFOLLOW checks the directory itself. */
    size_t n = strlen(g_jsr_cache_root);
    if (n && g_jsr_cache_root[n-1] == '/') g_jsr_cache_root[n-1] = 0;
}

static VkPipelineCache jsr_system_fg_cache(void) {
    struct jsr_pipeline_store *s = &g_jsr_system_pipelines;
    if (g_jsr_system_checked) return s->owner == g_dev ? s->cache : VK_NULL_HANDLE;
    if (!g_dev || !g_pd || !g_vk.GetPhysicalDeviceProperties || !g_vk.GetPhysicalDeviceProperties2 ||
        !g_vk.GetDeviceProcAddr) return VK_NULL_HANDLE;
    g_jsr_system_checked = 1;
    VkPhysicalDeviceProperties p;
    g_vk.GetPhysicalDeviceProperties(g_pd, &p);
    if (p.apiVersion < VK_API_VERSION_1_2 || p.driverVersion != 2150252597u) return VK_NULL_HANDLE;
    const char *model = strstr(p.deviceName, "740");
    if (!model || (model != p.deviceName && model[-1] >= '0' && model[-1] <= '9') ||
        (model[3] >= '0' && model[3] <= '9')) return VK_NULL_HANDLE;
    VkPhysicalDeviceDriverProperties driver = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &driver};
    g_vk.GetPhysicalDeviceProperties2(g_pd, &p2);
    if (driver.driverID != VK_DRIVER_ID_QUALCOMM_PROPRIETARY) return VK_NULL_HANDLE;

    jsr_pipeline_root();
    int dir = jsr_pipeline_dir(g_jsr_cache_root);
    if (dir < 0) return VK_NULL_HANDLE;
    int ready = !mkdirat(dir, JSR_SYSTEM_FOLDER, 0700) || errno == EEXIST;
    close(dir);
    if (!ready) return VK_NULL_HANDLE;
    snprintf(g_jsr_system_root, sizeof(g_jsr_system_root), "%s/" JSR_SYSTEM_FOLDER, g_jsr_cache_root);
    return jsr_pipeline_begin(s, g_jsr_system_root, g_dev, g_vk.GetDeviceProcAddr, &p);
}

static void jsr_close_pipelines(void) {
    jsr_pipeline_end(&g_jsr_pipelines, g_jsr_cache_root, g_dev, g_jsr_cfg.pipeline_cache == 1);
    jsr_pipeline_end(&g_jsr_system_pipelines, g_jsr_system_root, g_dev,
                     g_jsr_cfg.pipeline_cache == JSR_CACHE_SYSTEM);
    g_jsr_system_checked = 0;
}

static VkPipelineCache jsr_pipelines(void) {
    if (g_jsr_cfg.pipeline_cache != 1 || !g_vk.GetPhysicalDeviceProperties || !g_pd || !g_dev) return VK_NULL_HANDLE;
    if (g_jsr_pipelines.tried)
        return g_jsr_pipelines.owner == g_dev ? g_jsr_pipelines.cache : VK_NULL_HANDLE;
    jsr_pipeline_root();
    VkPhysicalDeviceProperties p;
    g_vk.GetPhysicalDeviceProperties(g_pd, &p);
    return jsr_pipeline_begin(&g_jsr_pipelines, g_jsr_cache_root, g_dev, g_vk.GetDeviceProcAddr, &p);
}
/* Borrow for a single pipeline creation on the render thread. The FG
 * engine can be prepared before the first effects pass. Never retain
 * the handle in the engine or export it from the compositor library. */
__attribute__((visibility("hidden")))
VkPipelineCache vkp_effects_pipeline_cache(VkDevice device) {
    if (!device || device != g_dev || !g_pd) return VK_NULL_HANDLE;
    if (!g_jsr_last_poll_ns) jsr_poll_conf();
    if (g_jsr_cfg.pipeline_cache == JSR_CACHE_SYSTEM) return jsr_system_fg_cache();
    return jsr_pipelines();
}
