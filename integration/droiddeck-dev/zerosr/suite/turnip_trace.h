/* Private paired replay only. Each source has a separate query range. Do
 * not wait for timestamps or print from the HTP and Neuron+ hot paths.
 * An input span can include inter-submit gaps during an early fold.
 * The output span includes the copies to host memory, never scanout. */
#ifndef ZERO_TURNIP_TRACE_H
#define ZERO_TURNIP_TRACE_H
#include <stdlib.h>
enum { PAIR_WARM = 32, PAIR_LIMIT = PAIR_WARM + 18000/2 };
static struct {
    VkQueryPool pool;
    PFN_vkCmdResetQueryPool reset;
    PFN_vkCmdWriteTimestamp stamp;
    PFN_vkGetQueryPoolResults read;
    PFN_vkDestroyQueryPool destroy;
    double period;
    uint64_t mask;
    unsigned retired, count, replies;
} trace;
static struct trace_answer { uint64_t ticket; uint32_t us; int used; } answers[PAIR_LIMIT];
static struct pair_row {
    unsigned long long ticket, a, b, input, shown;
    unsigned planned, generated;
    double hvx_ms, input_ms, output_ms, due_ms, start_ms, finish_ms;
    int htp_us;
} pairs[PAIR_LIMIT];

/* The worker calls this under g_npu_mu. Read only after joining it. */
void zero_replay_htp(uint64_t ticket, uint32_t elapsed_us) {
    if (!trace.count) return;
    /* Invalidating history advances the ticket counter by three. A
     * worker ticket is an opaque identity, never an array subscript. */
    REQUIRE(ticket && trace.replies < trace.count);
    answers[trace.replies].ticket = ticket;
    answers[trace.replies++].us = elapsed_us;
}
/* Called on the consumer thread after dequeue. Never infer generation
 * from the requested multiplier or from a nonzero display source. */
void zero_replay_neuron(uint64_t ticket, uint64_t a, uint64_t b, unsigned planned,
                        unsigned generated, double elapsed_ms) {
    if (!trace.count) return;
    REQUIRE(trace.retired < trace.count);
    struct pair_row *row = &pairs[trace.retired++];
    row->ticket = ticket;
    row->a = a;
    row->b = b;
    row->planned = planned;
    row->generated = generated;
    row->hvx_ms = elapsed_ms;
}
static void trace_open(VkInstance inst, VkPhysicalDevice pd, VkDevice dev, float period, unsigned count) {
    REQUIRE(count && count <= PAIR_LIMIT && period > 0);
    trace.count = count;
    for (unsigned i=0; i<count; ++i) pairs[i].htp_us = -1;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties props =
        (PFN_vkGetPhysicalDeviceQueueFamilyProperties)vk_loader_gipa()(inst,"vkGetPhysicalDeviceQueueFamilyProperties");
    REQUIRE(props);
    uint32_t n=1;
    VkQueueFamilyProperties family={0};
    props(pd,&n,&family);
    REQUIRE(n && family.timestampValidBits && family.timestampValidBits<=64);
    trace.mask = UINT64_MAX >> (64-family.timestampValidBits);
    trace.period = period * 1e-6;
#define TRACE_PROC(name) (PFN_vk##name)g_vk.GetDeviceProcAddr(dev,"vk" #name)
    PFN_vkCreateQueryPool create=TRACE_PROC(CreateQueryPool);
    trace.reset=TRACE_PROC(CmdResetQueryPool);
    trace.stamp=TRACE_PROC(CmdWriteTimestamp);
    trace.read=TRACE_PROC(GetQueryPoolResults);
    trace.destroy=TRACE_PROC(DestroyQueryPool);
#undef TRACE_PROC
    REQUIRE(create && trace.reset && trace.stamp && trace.read && trace.destroy);
    VkQueryPoolCreateInfo info={.sType=VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
        .queryType=VK_QUERY_TYPE_TIMESTAMP,.queryCount=4*count};
    OK(create(dev,&info,NULL,&trace.pool));
}
static void trace_begin(VkCommandBuffer cmd, unsigned idx) {
    if (!trace.count) return;
    trace.reset(cmd,trace.pool,idx,2);
    trace.stamp(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,trace.pool,idx);
}
static void trace_end(VkCommandBuffer cmd, unsigned idx) {
    if (trace.count) trace.stamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,trace.pool,idx+1);
}
static int answer_order(const void *a, const void *b) {
    uint64_t x=((const struct trace_answer *)a)->ticket;
    uint64_t y=((const struct trace_answer *)b)->ticket;
    return (x>y)-(x<y);
}

static void trace_close(VkDevice dev) {
    REQUIRE(trace.retired==trace.count);
    /* One replay per process. Keep long-run queries off Android's stack. */
    static uint64_t stamps[PAIR_LIMIT][4];
    OK(trace.read(dev,trace.pool,0,4*trace.count,sizeof(stamps),stamps,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT));
    trace.destroy(dev,trace.pool,NULL);
    qsort(answers,trace.replies,sizeof(*answers),answer_order);
    for(unsigned i=1;i<trace.replies;++i) REQUIRE(answers[i-1].ticket!=answers[i].ticket);
    unsigned matched=0;
    for (unsigned i=0; i<trace.count; ++i) {
        struct pair_row *r=&pairs[i];
        const struct trace_answer key = {.ticket = r->input};
        struct trace_answer *answer = bsearch(&key,answers,trace.replies,sizeof(*answers),answer_order);
        if (answer) {
            REQUIRE(answer->ticket && !answer->used && answer->us <= INT32_MAX);
            answer->used = 1;
            r->htp_us = (int)answer->us;
            ++matched;
        }
        r->input_ms = ((stamps[i][1]-stamps[i][0]) & trace.mask)*trace.period;
        r->output_ms = ((stamps[i][3]-stamps[i][2]) & trace.mask)*trace.period;
        printf("pair %u %llu %llu %llu %u %u %.5f %d %.5f %.5f %.5f %.5f %.5f %llu %llu\n",
               i+1,r->ticket,r->a,r->b,r->planned,r->generated,r->hvx_ms,r->htp_us,
               r->input_ms,r->output_ms,r->due_ms,r->start_ms,r->finish_ms,r->input,r->shown);
    }
    REQUIRE(matched==trace.replies);
}
#endif
