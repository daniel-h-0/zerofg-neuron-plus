"""Compile the renderer's cache selector and exercise it with deterministic Vulkan calls."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]

PREAMBLE = r"""
#include <stddef.h>
#define main original_storage_controls
#include "pipeline_cache_test.c"
#undef main
#define ROOT "cache"
#define LEGACY ROOT "/" JSR_PIPELINE_FILE
#define TURNIP ROOT "/" JSR_PIPELINE_TURNIP
#define SYSTEM ROOT "/" JSR_PIPELINE_SYSTEM
static VkDevice g_dev = (VkDevice)1;
static VkPhysicalDevice g_pd = (VkPhysicalDevice)3;
static struct { int pipeline_cache; } g_jsr_cfg;
static int g_jsr_last_poll_ns, queries;
static void jsr_poll_conf(void) { g_jsr_last_poll_ns++; }
static VkDriverId driver;
static void info(VkPhysicalDevice d, VkPhysicalDeviceProperties *p) {
    assert(d == g_pd);
    ++queries;
    *p = props;
}
static void details(VkPhysicalDevice d, VkPhysicalDeviceProperties2 *p) {
    assert(d == g_pd && p->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
    VkPhysicalDeviceDriverProperties *v = p->pNext;
    assert(v && v->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES);
    v->driverID = driver;
}
static struct {
    PFN_vkGetPhysicalDeviceProperties GetPhysicalDeviceProperties;
    PFN_vkGetPhysicalDeviceProperties2 GetPhysicalDeviceProperties2;
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr;
} g_vk = {info, details, lookup};
"""

CASES = r"""
static void identity(int turnip) {
    driver = turnip ? VK_DRIVER_ID_MESA_TURNIP : VK_DRIVER_ID_QUALCOMM_PROPRIETARY;
    props.driverVersion = turnip ? 109457507u : 2150252597u;
    props.apiVersion = VK_API_VERSION_1_2;
    strcpy(props.deviceName, turnip ? "Turnip Adreno (TM) 740" : "Adreno (TM) 740");
    props.vendorID = token.header.vendorID = 0x5143u;
    props.deviceID = token.header.deviceID = 0x43050a01u;
    props.pipelineCacheUUID[0] = token.header.pipelineCacheUUID[0] = turnip ? 43 : 42;
    token.payload = turnip ? 201 : 101;
}
static void begin(int warm) {
    expected = warm;
    g_jsr_cfg.pipeline_cache = 1;
    int count = queries;
    assert(jsr_pipelines() == handle && vkp_effects_pipeline_cache(dev) == handle);
    assert(!vkp_effects_pipeline_cache((VkDevice)9));
    assert(jsr_pipeline_active() && queries == count + 1);
    assert(g_jsr_pipelines.slot == (driver == VK_DRIVER_ID_MESA_TURNIP ? JSR_CACHE_TURNIP : JSR_CACHE_SYSTEM));
}
static void finish(int save) {
    g_jsr_cfg.pipeline_cache = save;
    jsr_close_pipelines();
    assert(!g_jsr_pipelines.tried && !g_jsr_pipelines.slot && !g_jsr_pipelines.from_legacy);
    assert(!g_jsr_writer.active && made == freed);
}
static void refuse(void) {
    g_jsr_cfg.pipeline_cache = 1;
    unsigned calls = made;
    for (int i=0; i<4; ++i) assert(!jsr_pipelines() && !vkp_effects_pipeline_cache(dev));
    assert(!jsr_pipeline_active() && calls == made);
    finish(1);
}
static void check(int warm) { begin(warm); finish(0); }
static ino_t inode_of(const char *name) {
    struct stat st;
    assert(!lstat(name,&st) && S_ISREG(st.st_mode) && st.st_nlink==1 && (st.st_mode&0777)==0600);
    return st.st_ino;
}
static void checkpoint(void) {
    jsr_pipeline_built();
    jsr_checkpoint_pipelines();
    assert(g_jsr_writer.active && !g_jsr_pipeline_dirty);
}
/* Simulate the app exiting before and after a checkpoint including the first migration. */
static void interrupt(int before_write, int migrate) {
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        renderer = pthread_self();
        pause_write = before_write;
        entered = completed = 0;
        begin(1);
        assert(g_jsr_pipelines.from_legacy == migrate);
        if (!migrate) ++token.payload;
        checkpoint();
        pthread_mutex_lock(&gate);
        while (!(before_write ? entered : completed)) pthread_cond_wait(&changed, &gate);
        _exit(0);
    }
    int status;
    assert(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==0);
    if (!before_write && !migrate) ++token.payload;
    check(1);
}
static void miss_controls(void) {
    /* A usable legacy image still exists. Masking a corrupt slot with it would fail these cases. */
    const size_t base = sizeof(struct jsr_pipeline_blob);
    const size_t offsets[] = {
        offsetof(struct jsr_pipeline_blob,version), offsetof(struct jsr_pipeline_blob,driver),
        offsetof(struct jsr_pipeline_blob,abi), offsetof(struct jsr_pipeline_blob,bytes),
        offsetof(struct jsr_pipeline_blob,fingerprint), base + sizeof(token)-1,
    };
    int fd = open(SYSTEM,O_RDWR|O_NOFOLLOW);
    assert(fd>=0);
    for (size_t i=0; i<sizeof(offsets)/sizeof(*offsets); ++i) {
        unsigned char x;
        assert(pread(fd,&x,1,offsets[i])==1);
        unsigned char wrong=x ^ 7;
        assert(pwrite(fd,&wrong,1,offsets[i])==1);
        check(0);
        assert(pwrite(fd,&x,1,offsets[i])==1);
        check(1);
    }
    assert(!close(fd));
    props.deviceID++; check(0); props.deviceID--;
    props.pipelineCacheUUID[5]++; check(0); props.pipelineCacheUUID[5]--;
    props.vendorID++; refuse(); props.vendorID--;
    props.deviceID=0; refuse(); identity(0);
    memset(props.pipelineCacheUUID,0,VK_UUID_SIZE); refuse(); identity(0);
    props.driverVersion++; refuse(); props.driverVersion--;
    driver=VK_DRIVER_ID_MESA_TURNIP; refuse(); identity(0);
    props.apiVersion--; refuse(); props.apiVersion++;
    strcpy(props.deviceName,"Adreno 7400"); refuse(); identity(0);
    g_vk.GetPhysicalDeviceProperties2=NULL; refuse(); g_vk.GetPhysicalDeviceProperties2=details;
    assert(!chmod(SYSTEM,0644)); check(0); assert(!chmod(SYSTEM,0600));
    assert(!link(SYSTEM,"duplicate")); check(0); assert(!unlink("duplicate"));
    assert(!rename(SYSTEM,"prior"));
    assert(!symlink(JSR_PIPELINE_FILE,SYSTEM)); check(0); assert(!unlink(SYSTEM));
    assert(!mkfifo(SYSTEM,0600)); check(0); assert(!unlink(SYSTEM));
    assert(!rename("prior",SYSTEM)); check(1);
}
int main(void) {
    assert(jsr_pipeline_policy("1")==1 && jsr_pipeline_policy("fg")==JSR_CACHE_FG);
    renderer=pthread_self();
    assert(!mkdir(ROOT,0700));
    identity(0);
    expected=0;
    assert(jsr_pipeline_begin(&store,ROOT,dev,lookup,&props)==handle);
    jsr_pipeline_end(&store,ROOT,dev,1);
    ino_t legacy=inode_of(LEGACY);
    g_jsr_cfg.pipeline_cache=0;
    assert(!jsr_pipelines() && !vkp_effects_pipeline_cache(dev));
    assert(access(TURNIP,F_OK) && access(SYSTEM,F_OK));
    identity(1); check(0);
    identity(0); check(1);
    interrupt(1,1);
    assert(access(SYSTEM,F_OK));
    /* A failed first copy must not suppress a retry with identical bytes. */
    char path[128];
    snprintf(path,sizeof(path),SYSTEM ".%ld.tmp",(long)getpid());
    int fd=open(path,O_CREAT|O_EXCL|O_WRONLY,0600);
    assert(fd>=0 && !close(fd));
    begin(1); checkpoint(); jsr_pipeline_finish(&g_jsr_writer);
    assert(g_jsr_pipelines.from_legacy && access(SYSTEM,F_OK));
    assert(!unlink(path)); finish(1);
    check(1);
    assert(!unlink(SYSTEM));
    interrupt(0,1);
    ino_t system=inode_of(SYSTEM);
    assert(system!=legacy);
    miss_controls();
    /* A changed payload on the second driver never displaces the first driver. */
    identity(1); begin(0); finish(1);
    ino_t turnip=inode_of(TURNIP);
    for (int i=0;i<8;++i) {
        identity(i&1);
        begin(1);
        assert(!g_jsr_pipelines.from_legacy);
        checkpoint(); finish(1);
        assert(inode_of(LEGACY)==legacy && inode_of(SYSTEM)==system && inode_of(TURNIP)==turnip);
    }
    interrupt(1,0); interrupt(0,0);
    begin(1);
    entered=completed=0;
    pause_write=1;
    ++token.payload; checkpoint();
    pthread_mutex_lock(&gate);
    while (!entered) pthread_cond_wait(&changed,&gate);
    pthread_mutex_unlock(&gate);
    ++token.payload; checkpoint();
    ++token.payload; checkpoint();
    pthread_mutex_lock(&gate);
    pause_write=0;
    pthread_cond_signal(&changed);
    pthread_mutex_unlock(&gate);
    finish(0);
    assert(entered==2 && completed==2);
    check(1);
    ino_t revised=inode_of(TURNIP);
    /* A short device read or failed create cannot replace working data. */
    begin(1);
    ++token.payload;
    incomplete=3;
    jsr_pipeline_built(); jsr_checkpoint_pipelines();
    assert(!g_jsr_writer.active);
    finish(1);
    incomplete=0;
    --token.payload;
    failed=1; expected=1; refuse(); failed=0;
    check(1);
    for (int i=0;i<4;++i) {
        identity(i&1);
        g_jsr_cfg.pipeline_cache=JSR_CACHE_FG;
        expected=i>=2;
        assert(!jsr_pipelines() && vkp_effects_pipeline_cache(dev)==handle);
        jsr_close_pipelines();
    }
    assert(inode_of(ROOT "/" JSR_TURNIP_FOLDER "/" JSR_PIPELINE_FILE));
    assert(inode_of(ROOT "/" JSR_SYSTEM_FOLDER "/" JSR_PIPELINE_FILE));
    assert(inode_of(TURNIP)==revised && inode_of(LEGACY)==legacy && inode_of(SYSTEM)==system);
    identity(0); check(1);
    expected=1;
    assert(jsr_pipeline_begin(&store,ROOT,dev,lookup,&props)==handle);
    jsr_pipeline_end(&store,ROOT,dev,0);
    assert(made==freed);
}
"""


class DriverCache(unittest.TestCase):
    def test_migration_isolation_and_shutdown(self):
        source = (ROOT / "compositor/jitter_sr_hook.h").read_text()
        policy = source[source.index("enum { JSR_CACHE_FG"):source.index("struct jsr_conf {")]
        provider = source[source.index("static struct jsr_pipeline_store g_jsr_pipelines;"):
                          source.index("#else\n#define jsr_pipelines() VK_NULL_HANDLE")]
        with tempfile.TemporaryDirectory() as work:
            path = Path(work) / "driver-test"
            subprocess.run([os.environ.get("HOST_CC", "cc"), "-std=gnu11", "-O2", "-Wall", "-Wextra",
                            "-Werror", "-DJSR_POST_DRIVER_CACHE=1", "-pthread", "-Icompositor",
                            "-Itests/native", "-x", "c", "-", "-o", path], cwd=ROOT,
                           input=PREAMBLE + policy + provider + CASES, check=True, text=True)
            subprocess.run([path], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    unittest.main()
