/* Include the kernel to exercise the exact launch switch in both modes. */
#include "../wws_native_chain.c"
#include "spu_float_scope.h"
#include <assert.h>

SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
void* volatile g_pm_flow_ctx;
int g_spu_hop_fast;

enum {
    STATS=0x27000, PRIMARY=0x27020, SECONDARY=0x2B020, AUXILIARY=0x2D020,
    RECORDS=0x2F020, MATRICES=0x30000, SPHERES=0x31000, BOXES=0x32000
};

static uint32_t bits(float value)
{
    uint32_t result;
    memcpy(&result,&value,sizeof(result));
    return result;
}

static void identity(uint8_t* ls,unsigned addr)
{
    for(unsigned i=0;i<4;i++)store_word(ls,addr+20*i,0x3f800000);
}

static uint32_t next(uint32_t* state)
{
    *state^=*state<<13;
    *state^=*state>>17;
    *state^=*state<<5;
    return *state;
}

static void fixture(uint8_t* ls,unsigned n,unsigned trial)
{
    memset(ls,0,SPU_LS_SIZE);
    for(unsigned i=0;i<3;i++)store_word(ls,0x16370+4*i,0x00010203+i*0x04040404);
    store_word(ls,0x1637C,0x10111213);
    store_word(ls,0x16A30,RECORDS);store_word(ls,0x16A60,MATRICES);
    store_word(ls,0x16A50,SPHERES);store_word(ls,0x16A40,BOXES);
    store_word(ls,0x16780,STATS);store_word(ls,0x167B0,PRIMARY);
    store_word(ls,0x16790,SECONDARY);store_word(ls,0x167A0,AUXILIARY);
    store_word(ls,0x167C0,1);
    ls[0x16810]=ls[0x16820]=1;
    ls[0x16830]=(trial%7)==1;
    store_word(ls,0x265E0,ls[0x16830]);
    store_word(ls,0x1BAE0+288,1);
    store_word(ls,0x1BAE4,bits(1.f));
    store_word(ls,0x1BAEC,bits(-2.f));
    identity(ls,0x169B0);identity(ls,0x16970);
    store_word(ls,0x169AC,0);
    store_word(ls,0x1699C,bits(1.f)); /* homogeneous w = z */
    store_word(ls,0x163B0,bits(1.f));store_word(ls,0x163C0,bits(-1.f));
    store_word(ls,0x16800,bits(1.f));
    store_word(ls,0x16878,bits(1.f));store_word(ls,0x16888,bits(0.25f));
    store_word(ls,0x1688C,bits(0.25f));store_word(ls,0x16890,bits(0.5f));
    for(unsigned i=0;i<5;i++) {
        unsigned plane=0x168A0+16*i;
        store_word(ls,plane+4*(i/2),bits(i%2?-1.f:1.f));
        store_word(ls,plane+12,bits(i==4?-1.f:-4.f));
    }

    uint32_t random=0xf95a87d3u^trial;
    static const uint32_t edges[]={
        0,0x80000000,1,0x807fffff,0x00800000,0x80800000,
        0x30800000,0x4effffff,0x7f7fffff,0x7f800000,0xff800000,
        0x7fc00000,0x7f800001,0xffc00001,0xffffffff
    };
    for(unsigned i=0;i<n;i++) {
        unsigned record=RECORDS+20*i, sphere=SPHERES+16*i;
        store_word(ls,record+4,bits(i%4==0?1.f:0.125f));
        store_word(ls,record+8,0x10000u+i%12);
        store_word(ls,record+12,1u+2*(i%3));
        identity(ls,MATRICES+64*i);
        for(unsigned axis=0;axis<3;axis++) {
            store_word(ls,BOXES+64*i+16*(axis+1)+4*axis,bits(1.f));
            store_word(ls,BOXES+64*i+16*(axis+1)+12,bits(0.25f));
        }
        store_word(ls,sphere,bits(((int)(next(&random)%41)-20)*0.25f));
        store_word(ls,sphere+4,bits(((int)(next(&random)%41)-20)*0.25f));
        store_word(ls,sphere+8,bits(((int)(next(&random)%64)-8)*0.25f));
        store_word(ls,sphere+12,bits(0.25f+(i%7)*0.25f));
        if(trial%4==1) {
            unsigned lane=next(&random)%4;
            store_word(ls,sphere+4*lane,edges[(trial+i)%(sizeof(edges)/sizeof(*edges))]);
            store_word(ls,record+4,next(&random));
        } else if(trial%4==2) {
            /* Equality and both neighboring float encodings at the x plane. */
            store_word(ls,sphere,bits(5.f)+(i%3)-1);
            store_word(ls,sphere+8,bits(4.f));
            store_word(ls,sphere+12,bits(1.f));
            store_word(ls,record+4,0);
        }
    }
    if(trial%16==3) {
        uint32_t edge=edges[(trial/16)%(sizeof(edges)/sizeof(*edges))];
        store_word(ls,0x1699C,edge);
        store_word(ls,0x168BC,edge);
    }
}

static void select_neon(const char* setting)
{
    assert(setenv("MOTORSTORM_WWS_CLASSIFY_NEON",setting,1)==0);
    atomic_store_explicit(&classify_neon,-1,memory_order_relaxed);
}

static void compare(const uint8_t* input,uint8_t* scalar_ls,uint8_t* vector_ls,unsigned n)
{
    memcpy(scalar_ls,input,SPU_LS_SIZE);
    memcpy(vector_ls,input,SPU_LS_SIZE);
    select_neon("0");
    assert(ms_wws_classify_batch(scalar_ls,n));
    if(n)assert(atomic_load_explicit(&classify_neon,memory_order_relaxed)==0);
    select_neon("1");
    assert(ms_wws_classify_batch(vector_ls,n));
    if(n)assert(atomic_load_explicit(&classify_neon,memory_order_relaxed)==1);
    assert(!memcmp(scalar_ls,vector_ls,SPU_LS_SIZE));
}

static void differential(uint8_t* input,uint8_t* scalar_ls,uint8_t* vector_ls)
{
    const unsigned sizes[]={0,1,2,3,4,5,7,8,16,63,64};
    unsigned batches=0, spheres=0, prefixes=0;
    unsigned outcomes[4]={0};
    for(unsigned trial=0;trial<3520;trial++) {
        unsigned n=sizes[trial%(sizeof(sizes)/sizeof(*sizes))];
        fixture(input,n,trial);
        compare(input,scalar_ls,vector_ls,n);
        ++batches;
        spheres+=n;
        for(unsigned reason=0;reason<4;reason++)outcomes[reason]+=word(vector_ls,STATS+4*reason);
        /* Prefix counters expose the rejection reason for each incremental
         * sphere. Whole LS comparison also checks list ordering and masks. */
        for(unsigned prefix=1;prefix<n;prefix++) {
            compare(input,scalar_ls,vector_ls,prefix);
            ++prefixes;
        }
    }
    assert(spheres>=50000);
    assert(outcomes[0]&&outcomes[1]&&outcomes[2]&&outcomes[3]);
    printf("PASS %u spheres in %u batches, %u ordered prefix checks; occluded=%u frustum=%u size=%u kept=%u\n",
           spheres,batches,prefixes,outcomes[0],outcomes[1],outcomes[2],outcomes[3]);
}

static void layout_guards(uint8_t* input,uint8_t* before)
{
    const unsigned aliases[][2]={{0x16A30,0x168A0},{0x16780,0x16970},{0x167B0,0x169B0}};
    for(unsigned i=0;i<sizeof(aliases)/sizeof(*aliases);i++) {
        fixture(input,1,0);
        store_word(input,aliases[i][0],aliases[i][1]);
        memcpy(before,input,SPU_LS_SIZE);
        assert(!ms_wws_classify_batch(input,1));
        assert(!memcmp(before,input,SPU_LS_SIZE));
    }
    puts("PASS 3 overlapping LS layouts rejected without mutation");
}

static uint64_t nanoseconds(void)
{
    struct timespec now;
    assert(clock_gettime(CLOCK_MONOTONIC_RAW,&now)==0);
    return (uint64_t)now.tv_sec*1000000000+now.tv_nsec;
}

static void benchmark(uint8_t* ls,unsigned n)
{
    const unsigned rounds=4000000/n;
    fixture(ls,n,4);
    uint64_t start=nanoseconds();
    for(unsigned i=0;i<rounds;i++) {
        store_word(ls,0x16770,0);
        store_word(ls,0x17AC0,0);
        store_word(ls,0x17AD0,0);
        store_word(ls,0x16AB0,0);
        assert(ms_wws_classify_batch(ls,n));
    }
    printf("BENCH neon=%d batch=%u spheres=%u ns/sphere=%.3f\n",
           classify_neon_enabled(),n,n*rounds,(double)(nanoseconds()-start)/(n*rounds));
}

int main(int argc,char** argv)
{
    uint8_t* memory=malloc(3u*SPU_LS_SIZE);
    assert(memory);
    uint64_t original=ms_rtz_enter();
    if(argc==1) {
        differential(memory,memory+SPU_LS_SIZE,memory+2u*SPU_LS_SIZE);
        layout_guards(memory,memory+SPU_LS_SIZE);
    } else {
        assert(argc==2);
        unsigned n=(unsigned)atoi(argv[1]);
        assert(n==1||n==64);
        benchmark(memory,n);
    }
    ms_rtz_leave(original);
    free(memory);
    return 0;
}
