#include "wws_native_chain.h"
#include "ps3emu/passive_metrics.h"

#if PS3_PASSIVE_METRICS
#define WWS_DIAGNOSTIC(...) __VA_ARGS__
#else
#define WWS_DIAGNOSTIC(...)
#endif
#include "spu_thread_rtz.h"
#include "spu_job_scope.h"
#include "native_geometry.h"
#include <TargetConditionals.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>

void ms_wws_chain_capture(const spu_context* ctx, unsigned entry)
{
#if PS3_PASSIVE_METRICS
    static atomic_int enabled = -1;
    static atomic_uint calls[2], saved[2];
    unsigned kind=entry==0xDCBC;
    int active = atomic_load_explicit(&enabled, memory_order_relaxed);
    if (active < 0) {
        const char* dir = getenv("MOTORSTORM_WWS_CAPTURE");
        active = dir && *dir;
        atomic_store_explicit(&enabled, active, memory_order_relaxed);
    }
    if (!active || !ctx->gpr[kind?18:83]._u32[0] || atomic_load_explicit(&saved[kind], memory_order_relaxed) >= 32) return;
    unsigned call = atomic_fetch_add_explicit(&calls[kind], 1, memory_order_relaxed);
    if (call >= 8 && call % 512) return;
    unsigned slot = atomic_fetch_add_explicit(&saved[kind], 1, memory_order_relaxed);
    if (slot >= 32) return;
    ms_wws_chain_fixture* f = calloc(1, sizeof(*f));
    if (!f) return;
    uint64_t fpcr = 0;
#if defined(__aarch64__)
    __asm__ volatile("mrs %0, fpcr":"=r"(fpcr));
#endif
    const uint32_t h[] = {0x4d535731, 1, sizeof(*f), entry, ctx->pc, ctx->steps,
        ctx->image_id, ctx->resident_ovl, ctx->policy_mode, ctx->host_depth,
        ctx->int_enable, ctx->event_mask, ctx->event_status, ctx->status,
        (uint32_t)fpcr, (uint32_t)(fpcr >> 32), call};
    memcpy(f->header, h, sizeof(h)); memcpy(f->gpr, ctx->gpr, sizeof(f->gpr));
    memcpy(f->ls, ctx->ls, sizeof(f->ls));
    const char* dir = getenv("MOTORSTORM_WWS_CAPTURE");
    char path[4096];
    int n = snprintf(path, sizeof(path), "%s/wws-%04x-%02u.bin", dir, entry, slot);
    if (n > 0 && (size_t)n < sizeof(path)) {
        mkdir(dir, 0700);
        FILE* out = fopen(path, "wb");
        if (out) { if (fwrite(f, sizeof(*f), 1, out) != 1) perror("WWS capture"); fclose(out); }
    }
    free(f);
#else
    (void)ctx; (void)entry;
#endif
}

/* Values retain the SPU format, including extended finite exponents. These
 * arithmetic primitives are shared with the independently tested exact ARM
 * implementation; the algorithm below operates on objects, not registers. */
typedef u128 Vec;
#if defined(__GNUC__) || defined(__clang__)
#define WWS_ALWAYS_INLINE __attribute__((always_inline))
#else
#define WWS_ALWAYS_INLINE
#endif
static inline WWS_ALWAYS_INLINE Vec splat(uint32_t v) { Vec r={{0}};for(unsigned i=0;i<4;i++)r._u32[i]=v;return r; }
static inline WWS_ALWAYS_INLINE Vec lane(Vec v,unsigned i) { return splat(v._u32[i]); }
static inline WWS_ALWAYS_INLINE Vec with_w(Vec v,uint32_t w) { v._u32[3]=w;return v; }
static inline WWS_ALWAYS_INLINE Vec mul(Vec a,Vec b) { return spu_fm(a,b); }
static inline WWS_ALWAYS_INLINE Vec add(Vec a,Vec b) { return spu_fa(a,b); }
static inline WWS_ALWAYS_INLINE Vec sub(Vec a,Vec b) { return spu_fs(a,b); }
static inline WWS_ALWAYS_INLINE Vec madd(Vec a,Vec b,Vec c) { return spu_fma(a,b,c); }
static inline WWS_ALWAYS_INLINE Vec nms(Vec a,Vec b,Vec c) { return spu_fnms(a,b,c); }
static inline WWS_ALWAYS_INLINE int gt(Vec a,Vec b) { return spu_fcgt(a,b)._u32[0]!=0; }
static inline WWS_ALWAYS_INLINE Vec negate(Vec v) { return spu_xor(v,splat(0x80000000)); }
static inline WWS_ALWAYS_INLINE Vec zero(void) { return splat(0); }
static inline WWS_ALWAYS_INLINE Vec one(void) { return splat(0x3f800000); }
static inline WWS_ALWAYS_INLINE uint32_t word(const uint8_t* p,unsigned a) { uint32_t v;memcpy(&v,p+a,4);return SPU_BSWAP32(v); }
static inline WWS_ALWAYS_INLINE void store_word(uint8_t* p,unsigned a,uint32_t v) { v=SPU_BSWAP32(v);memcpy(p+a,&v,4); }
static inline WWS_ALWAYS_INLINE Vec quad(const uint8_t* p,unsigned a) {
#if defined(__aarch64__)
    return spu__nv_u128(vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p+a))));
#else
    Vec v;for(unsigned i=0;i<4;i++)v._u32[i]=word(p,a+4*i);return v;
#endif
}
static inline WWS_ALWAYS_INLINE void store_quad(uint8_t* p,unsigned a,Vec v) {
#if defined(__aarch64__)
    vst1q_u8(p+a,vrev32q_u8(vreinterpretq_u8_u32(vld1q_u32(v._u32))));
#else
    for(unsigned i=0;i<4;i++)store_word(p,a+4*i,v._u32[i]);
#endif
}
static inline WWS_ALWAYS_INLINE void increment(uint8_t* p,unsigned a) { store_word(p,a,word(p,a)+1); }
static inline WWS_ALWAYS_INLINE unsigned increment_counter(uint8_t* p,unsigned a) {
    Vec v=quad(p,a);unsigned before=v._u32[0];store_quad(p,a,spu_ai(v,1));return before;
}
static inline WWS_ALWAYS_INLINE int flag(const uint8_t* p,unsigned a) { return p[a]!=0; }
static inline WWS_ALWAYS_INLINE Vec scalar(const uint8_t* p,unsigned a) { return splat(word(p,a)); }
#if defined(__aarch64__)
static inline WWS_ALWAYS_INLINE int wws_rtz_active(void) {
    uint64_t mode; __asm__ volatile("mrs %0, fpcr":"=r"(mode));
    return (mode & 0xc00000ull)==0xc00000ull && !(mode & 0x9f02ull);
}
static inline WWS_ALWAYS_INLINE float wws_u32_f32(uint32_t u) { float f; memcpy(&f,&u,4); return f; }
static inline WWS_ALWAYS_INLINE uint32_t wws_f32_u32(float f) { uint32_t u; memcpy(&u,&f,4); return u; }
static inline WWS_ALWAYS_INLINE float wws_sfmul(float a,float b) {
    float r; __asm__ volatile("fmul %s0, %s1, %s2":"=w"(r):"w"(a),"w"(b)); return r;
}
static inline WWS_ALWAYS_INLINE float wws_sfmadd(float a,float b,float c) {
    float r; __asm__ volatile("fmadd %s0, %s1, %s2, %s3":"=w"(r):"w"(a),"w"(b),"w"(c)); return r;
}
static inline WWS_ALWAYS_INLINE float wws_sfnmsub(float a,float b,float c) {
    /* SPU fnms(a,b,c) = c - a*b = ARM fnmsub? No: ARM fmsub d,n,m,a = a - n*m! */
    float r; __asm__ volatile("fmsub %s0, %s1, %s2, %s3":"=w"(r):"w"(a),"w"(b),"w"(c)); return r;
}
static inline WWS_ALWAYS_INLINE float wws_sfadd(float a,float b) {
    float r; __asm__ volatile("fadd %s0, %s1, %s2":"=w"(r):"w"(a),"w"(b)); return r;
}
static inline WWS_ALWAYS_INLINE float wws_sfsub(float a,float b) {
    float r; __asm__ volatile("fsub %s0, %s1, %s2":"=w"(r):"w"(a),"w"(b)); return r;
}
static inline WWS_ALWAYS_INLINE uint32_t wws_canon_zero(float f) {
    uint32_t u = wws_f32_u32(f);
    return (u & 0x7fffffffu) ? u : 0u;
}
static inline WWS_ALWAYS_INLINE int wws_in_range_u32(uint32_t u) {
    uint32_t a = u & 0x7fffffffu;
    return u == 0u || (a >= 0x30800000u && a < 0x4e800000u);
}
static inline WWS_ALWAYS_INLINE int wws_xyz_in_range(Vec v) {
    return wws_in_range_u32(v._u32[0]) && wws_in_range_u32(v._u32[1]) && wws_in_range_u32(v._u32[2]);
}
#endif
static inline WWS_ALWAYS_INLINE Vec length3_rtz(Vec v,int rtz_ok) {
#if defined(__aarch64__)
    if(__builtin_expect(rtz_ok && wws_xyz_in_range(v),1)) {
        float vx=wws_u32_f32(v._u32[0]), vy=wws_u32_f32(v._u32[1]), vz=wws_u32_f32(v._u32[2]);
        float sq=wws_sfmadd(vz,vz,wws_sfmadd(vy,vy,wws_sfmul(vx,vx)));
        uint32_t sq_u=wws_canon_zero(sq);
        if(__builtin_expect(sq_u && wws_in_range_u32(sq_u),1)) {
            Vec sqv=splat(sq_u);
            Vec rec=ms_job_fi(sqv,spu_frsqest(sqv));
            uint32_t rec_u=rec._u32[0];
            if(__builtin_expect(wws_in_range_u32(rec_u),1)) {
                float r=wws_u32_f32(rec_u), s=wws_u32_f32(sq_u);
                float est=wws_sfmul(r,s);
                float corr=wws_sfnmsub(r,est,wws_u32_f32(0x3f800001u));
                float res=wws_sfmadd(corr,wws_sfmul(est,0.5f),est);
                return splat(wws_canon_zero(res));
            }
        }
    }
#else
    (void)rtz_ok;
#endif
    Vec q=mul(v,v),y=spu_rotqbyi(v,4),z=spu_rotqbyi(v,8);
    Vec square=madd(z,z,madd(y,y,q));
    Vec reciprocal=ms_job_fi(square,spu_frsqest(square));
    Vec estimate=mul(reciprocal,square);
    Vec correction=nms(reciprocal,estimate,splat(0x3f800001));
    return lane(madd(correction,mul(estimate,splat(0x3f000000)),estimate),0);
}
static inline WWS_ALWAYS_INLINE Vec length3(Vec v) { return length3_rtz(v,0); }
static inline WWS_ALWAYS_INLINE Vec reciprocal(Vec v) { return ms_job_fi(v,spu_frest(v)); }
static inline WWS_ALWAYS_INLINE Vec transform_rtz(const Vec matrix[4],Vec point,int m_in_range) {
#if defined(__aarch64__)
    if(__builtin_expect(m_in_range && ms_geometry_in_range(ms_geometry_vec(point)),1)) {
        uint32x4_t a=ms_geometry_mul(ms_geometry_vec(matrix[0]),vdupq_n_u32(point._u32[0]));
        uint32x4_t b=ms_geometry_mul(ms_geometry_vec(matrix[1]),vdupq_n_u32(point._u32[1]));
        uint32x4_t c=ms_geometry_madd(ms_geometry_vec(matrix[2]),vdupq_n_u32(point._u32[2]),a);
        uint32x4_t d=ms_geometry_madd(ms_geometry_vec(matrix[3]),vdupq_n_u32(point._u32[3]),b);
        return ms_geometry_u128(ms_geometry_zero(ms_geometry_add(c,d)));
    }
#else
    (void)m_in_range;
#endif
    Vec a=mul(matrix[0],lane(point,0)),b=mul(matrix[1],lane(point,1));
    return add(madd(matrix[2],lane(point,2),a),madd(matrix[3],lane(point,3),b));
}
static inline WWS_ALWAYS_INLINE Vec dot3(Vec a,Vec b) {
    return lane(madd(spu_rotqbyi(a,8),spu_rotqbyi(b,8),
        madd(spu_rotqbyi(a,4),spu_rotqbyi(b,4),mul(a,b))),0);
}
static inline WWS_ALWAYS_INLINE Vec plane_distance_rtz(Vec plane,Vec position,int pos_ok) {
#if defined(__aarch64__)
    if(__builtin_expect(pos_ok && ms_geometry_in_range(ms_geometry_vec(plane)),1)) {
        float px=wws_u32_f32(plane._u32[0]), py=wws_u32_f32(plane._u32[1]),
              pz=wws_u32_f32(plane._u32[2]), pw=wws_u32_f32(plane._u32[3]);
        float sx=wws_u32_f32(position._u32[0]), sy=wws_u32_f32(position._u32[1]),
              sz=wws_u32_f32(position._u32[2]);
        float d=wws_sfadd(wws_sfmadd(pz,sz,wws_sfmadd(py,sy,wws_sfmul(px,sx))),pw);
        return splat(wws_canon_zero(d));
    }
#else
    (void)pos_ok;
#endif
    return add(dot3(plane,position),lane(plane,3));
}
static inline WWS_ALWAYS_INLINE Vec plane_distance(Vec plane,Vec position) { return plane_distance_rtz(plane,position,0); }
static inline WWS_ALWAYS_INLINE void read_matrix(const uint8_t* p,unsigned a,Vec out[4]) { for(unsigned i=0;i<4;i++)out[i]=quad(p,a+16*i); }

/* Oriented box transform: fold each original extent into its axis, transform
 * the centre/directions, then split transformed directions into length+unit
 * axis. Operation order and the 1+ulp refinement constants match 0x7B30. */
static void transform_box(Vec box[4],const Vec matrix[4],int m_in_range,int rtz_ok) {
    box[0]=transform_rtz(matrix,with_w(box[0],0x3f800000),m_in_range);
    for(unsigned i=1;i<4;i++) {
        Vec direction=transform_rtz(matrix,with_w(mul(box[i],lane(box[i],3)),0),m_in_range);
        Vec length=length3_rtz(direction,rtz_ok), inv=reciprocal(length);
        Vec correction=nms(length,inv,splat(0x3f800001));
        Vec scaled=mul(direction,inv);
        box[i]=with_w(madd(correction,scaled,scaled),length._u32[0]);
    }
}
static void box_corners(const Vec box[4],Vec corners[8]) {
    Vec x=with_w(mul(box[2],lane(box[2],3)),0);
    Vec y=with_w(mul(box[1],lane(box[1],3)),0);
    Vec z=with_w(mul(box[3],lane(box[3],3)),0);
    Vec centre=with_w(box[0],0x3f800000),diff=add(z,negate(x)),sum=add(x,z);
    Vec low=sub(centre,y),high=add(centre,y);
    corners[0]=add(high,sum);corners[1]=add(low,sum);
    corners[2]=add(high,diff);corners[3]=add(low,diff);
    corners[4]=sub(high,diff);corners[5]=sub(low,diff);
    corners[6]=sub(high,sum);corners[7]=sub(low,sum);
}
static int box_plane_test(const Vec corners[8],const uint8_t* p,unsigned planes,
                          const Vec* decoded,unsigned count,int any_negative) {
    /* Across-corner SIMD: each lane is a different corner. The retained
     * geometry range proof permits plain ARM RTZ here; other inputs use the
     * exact extended-SPU path below. No scratch GPR reconstruction is needed. */
    ms_geometry_corners packed;uint32_t xyz[3][8];int vector_ok=1;
    for(unsigned c=0;c<8;c++) {
        vector_ok&=ms_geometry_in_range(ms_geometry_vec(corners[c]));
        for(unsigned axis=0;axis<3;axis++)xyz[axis][c]=corners[c]._u32[axis];
    }
    for(unsigned half=0;half<2;half++) {
        packed.x[half]=vld1q_u32(xyz[0]+4*half);packed.y[half]=vld1q_u32(xyz[1]+4*half);
        packed.z[half]=vld1q_u32(xyz[2]+4*half);
    }
    for(unsigned i=0;i<count;i++) {
        Vec plane=decoded?decoded[i]:quad(p,planes+16*i);int hit=any_negative?0:1;
        if(vector_ok&&ms_geometry_in_range(ms_geometry_vec(plane))) {
            if(ms_geometry_plane(&packed,plane,any_negative))return 1;
            continue;
        }
        for(unsigned j=0;j<8;j++) {
            Vec distance=plane_distance(plane,corners[j]);
            if(any_negative)hit|=gt(zero(),distance);else hit&=gt(distance,zero());
        }
        if(hit)return 1;
    }
    return 0;
}
typedef struct ClassifyView {
    Vec view[4], projection[4], offsets[2], size_scale;
    int view_ok, projection_ok;
} ClassifyView;

typedef struct ClassifyFrustum {
    Vec axis, origin, cone, cap, planes[5];
#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON)
    uint32x4_t plane_columns[4];
    int planes_ok;
#endif
} ClassifyFrustum;

#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON)
static atomic_int classify_neon=-1;

static int classify_neon_enabled(void) {
    int active=atomic_load_explicit(&classify_neon,memory_order_relaxed);
    if(active<0) {
        const char* value=getenv("MOTORSTORM_WWS_CLASSIFY_NEON");
        active=!value||strcmp(value,"0");
        atomic_store_explicit(&classify_neon,active,memory_order_relaxed);
    }
    return active;
}

static void pack_frustum_planes(ClassifyFrustum* frustum) {
    frustum->planes_ok=1;
    for(unsigned i=0;i<4;i++)
        frustum->planes_ok&=ms_geometry_in_range(ms_geometry_vec(frustum->planes[i]));
    for(unsigned i=0;i<4;i++) {
        const uint32_t column[]={frustum->planes[0]._u32[i],frustum->planes[1]._u32[i],
                                 frustum->planes[2]._u32[i],frustum->planes[3]._u32[i]};
        frustum->plane_columns[i]=vld1q_u32(column);
    }
}
#endif

static int frustum_sphere_reject(const ClassifyFrustum* frustum,Vec sphere,int neon) {
    Vec radius=lane(sphere,3),axis=frustum->axis,origin=frustum->origin;
    Vec cone=frustum->cone,cap=mul(radius,frustum->cap);
    Vec offset=sub(sphere,nms(axis,lane(cap,0),origin));
    Vec projection=dot3(axis,offset),distance=dot3(offset,offset);
    if(!gt(projection,zero()) || gt(mul(mul(lane(cone,2),lane(cone,2)),distance),mul(projection,projection)))return 1;
    offset=sub(sphere,origin);projection=negate(dot3(axis,offset));distance=dot3(offset,offset);
    if(gt(projection,zero()) && !gt(mul(mul(lane(cone,3),lane(cone,3)),distance),mul(projection,projection)) &&
       gt(distance,mul(radius,radius)))return 1;
    unsigned first=0;
#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON)
    if(neon&&frustum->planes_ok&&ms_geometry_in_range(ms_geometry_vec(sphere))) {
        const uint32x4_t* pl=frustum->plane_columns;
        uint32x4_t d=ms_geometry_dot(vdupq_n_u32(sphere._u32[0]),vdupq_n_u32(sphere._u32[1]),
            vdupq_n_u32(sphere._u32[2]),pl[0],pl[1],pl[2],pl[3]);
        /* The geometry bound also covers subtracting a radius on the same lattice. */
        d=ms_geometry_add(d,vdupq_n_u32(sphere._u32[3]^0x80000000u));
        if(!spu__nv_all4(ms_geometry_side(d,1)))return 1;
        first=4;
    }
#else
    (void)neon;
#endif
    for(unsigned i=first;i<5;i++)
        if(!gt(zero(),sub(plane_distance(frustum->planes[i],sphere),radius)))return 1;
    return 0;
}
typedef struct LazyBox { Vec corners[8];int ready,m_in_range,rtz_ok;const Vec* matrix;unsigned address; } LazyBox;
static const Vec* get_corners(LazyBox* box,const uint8_t* p) {
    if(!box->ready) {
        Vec local[4];read_matrix(p,box->address,local);transform_box(local,box->matrix,box->m_in_range,box->rtz_ok);
        box_corners(local,box->corners);box->ready=1;
    }
    return box->corners;
}
static int occluded(const uint8_t* p,Vec sphere,LazyBox* box,int rtz_ok) {
    unsigned count=word(p,0x265E0);Vec radius=lane(sphere,3);
#if defined(__aarch64__)
    const int sphere_ok=rtz_ok && ms_geometry_in_range(ms_geometry_vec(sphere));
    const float sx=wws_u32_f32(sphere._u32[0]), sy=wws_u32_f32(sphere._u32[1]),
                sz=wws_u32_f32(sphere._u32[2]), sr=wws_u32_f32(sphere._u32[3]);
#else
    (void)rtz_ok;
#endif
    for(unsigned i=0;i<count;i++) {
        unsigned planes=0x1BAE0+304*word(p,0x265F0+4*i),n=word(p,planes+288);
        int sphere_outside=0;
        for(unsigned j=0;j<n;j++) {
            Vec pl=quad(p,planes+16*j);
#if defined(__aarch64__)
            if(__builtin_expect(sphere_ok && ms_geometry_in_range(ms_geometry_vec(pl)),1)) {
                float d=wws_sfadd(wws_sfmadd(wws_u32_f32(pl._u32[2]),sz,
                    wws_sfmadd(wws_u32_f32(pl._u32[1]),sy,wws_sfmul(wws_u32_f32(pl._u32[0]),sx))),
                    wws_u32_f32(pl._u32[3]));
                if(wws_sfsub(d,sr)<0.0f) { sphere_outside=1;break; }
                continue;
            }
#endif
            if(gt(zero(),sub(plane_distance(pl,sphere),radius))) {
                sphere_outside=1;break;
            }
        }
        if(!sphere_outside || !box_plane_test(get_corners(box,p),p,planes,NULL,n,1))return 1;
    }
    return 0;
}
static inline WWS_ALWAYS_INLINE Vec projected_ndc(Vec point,Vec w) {
    Vec inverse=reciprocal(w);
    Vec correction=nms(w,inverse,splat(0x3f800001));
    Vec scaled=mul(point,inverse);
    return madd(correction,scaled,scaled);
}

static int projected_size_reject(const ClassifyView* camera,Vec sphere,Vec weight,int neon) {
    Vec centre=with_w(transform_rtz(camera->view,with_w(sphere,0x3f800000),camera->view_ok),0x3f800000);
    Vec radius=lane(sphere,3);
    Vec a=with_w(madd(radius,camera->offsets[0],centre),0x3f800000);
    Vec b=with_w(madd(radius,camera->offsets[1],centre),0x3f800000);
    a=transform_rtz(camera->projection,a,camera->projection_ok);
    b=transform_rtz(camera->projection,b,camera->projection_ok);
#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON)
    if(neon) {
        /* XY from both points share one exact reciprocal/refinement sequence. */
        Vec xy=ms_geometry_u128(vcombine_u32(vget_low_u32(ms_geometry_vec(a)),vget_low_u32(ms_geometry_vec(b))));
        Vec w=ms_geometry_u128(vcombine_u32(vdup_n_u32(a._u32[3]),vdup_n_u32(b._u32[3])));
        a=projected_ndc(xy,w);
        b=spu_rotqbyi(a,8);
    } else
#else
    (void)neon;
#endif
    {
        a=projected_ndc(a,lane(a,3));
        b=projected_ndc(b,lane(b,3));
    }
    a._u32[2]=b._u32[2]=0;
    Vec delta=sub(a,b);weight=mul(weight,camera->size_scale);
    return gt(mul(weight,weight),dot3(delta,delta));
}

typedef struct Range { unsigned lo,size; } Range;
static int valid_range(Range r,unsigned alignment) { return r.lo%alignment==0 && r.lo<=SPU_LS_SIZE && r.size<=SPU_LS_SIZE-r.lo; }
static int overlap(Range a,Range b) { return a.size&&b.size&&a.lo<b.lo+b.size&&b.lo<a.lo+a.size; }

/* Reject unsupported layouts before any write. The original runs on rejection.
 * In particular a batch that might flush the 4096-entry DMA buffer must retain
 * its original publication point. Native code never changes that protocol. */
int ms_wws_classify_batch(uint8_t* p,unsigned count) {
    if(!count)return 1;
    if(count>256)return 0;
    unsigned records=word(p,0x16A30),matrices=word(p,0x16A60),spheres=word(p,0x16A50),boxes=word(p,0x16A40);
    unsigned stats=word(p,0x16780),primary=word(p,0x167B0),secondary=word(p,0x16790),auxiliary=word(p,0x167A0);
    unsigned main_count=word(p,0x16770),second_count=word(p,0x17AC0),aux_count=word(p,0x17AD0),special_count=word(p,0x16AB0);
    if(main_count>=4096 || count>=4096-main_count || second_count>2048 || count>2048-second_count ||
       aux_count>2048 || special_count>1024 || count>1024-special_count || word(p,0x265E0)>64)return 0;
    const uint32_t shuffle[4]={0x00010203,0x04050607,0x08090a0b,0x10111213};
    for(unsigned i=0;i<4;i++)if(word(p,0x16370+4*i)!=shuffle[i])return 0;
    Range inputs[]={{records,count*20},{matrices,count*64},{spheres,count*16},{boxes,count*64},{0x16370,0x16AC0-0x16370},{0x1BAE0,0x26F10-0x1BAE0}};
    Range outputs[]={{stats,32},{primary,16384},{secondary,secondary?8192:0},{auxiliary,auxiliary?8192:0},
        {0x16AC0,4096},{0x17AE0,8192},{0x19AE0,8192}};
    for(unsigned i=0;i<4;i++)if(!valid_range(inputs[i],16)||inputs[i].lo<0x27000||inputs[i].lo+inputs[i].size>0x3B000)return 0;
    for(unsigned i=0;i<sizeof(outputs)/sizeof(*outputs);i++) {
        if(!valid_range(outputs[i],4))return 0;
        if(i<4&&outputs[i].size&&(outputs[i].lo<0x27000||outputs[i].lo+outputs[i].size>0x3B000))return 0;
        for(unsigned j=0;j<sizeof(inputs)/sizeof(*inputs);j++)if(overlap(outputs[i],inputs[j]))return 0;
        for(unsigned j=0;j<i;j++)if(overlap(outputs[i],outputs[j]))return 0;
    }
    for(unsigned i=0;i<4;i++) {
        for(unsigned j=0;j<i;j++)if(overlap(inputs[i],inputs[j]))return 0;
        for(unsigned j=4;j<sizeof(inputs)/sizeof(*inputs);j++)if(overlap(inputs[i],inputs[j]))return 0;
    }
    for(unsigned i=0;i<count;i++)if((word(p,records+20*i+8)&65535)>11)return 0;
    for(unsigned i=0;i<word(p,0x265E0);i++) {
        unsigned index=word(p,0x265F0+4*i);
        if(index>=144 || word(p,0x1BAE0+304*index+288)>18)return 0;
    }
    const unsigned mode=word(p,0x167C0);
    const unsigned base_lod=mode<17 ? 1u<<(mode+15) : 0;
    const int do_size=flag(p,0x16810), do_depth=flag(p,0x16920), do_frustum=flag(p,0x16820);
    const int do_occlude=flag(p,0x16830) && word(p,0x265E0)!=0;
    const unsigned base_idx=word(p,0x26F00);
    const Vec lod_plane=quad(p,0x16840), depth_plane=quad(p,0x168F0), scale_c=quad(p,0x16850);
#if defined(__aarch64__)
    const int rtz_ok=wws_rtz_active();
#else
    const int rtz_ok=0;
#endif
    int neon=0;
    ClassifyView camera;
    ClassifyFrustum frustum;
#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON)
    neon=rtz_ok && ((do_size&&!do_depth)||do_frustum) && classify_neon_enabled();
#endif
    /* All constants lie in the protected input range 0x16370..0x16AC0.
     * The loop writes records, stats, lists and their fixed counters only. */
    if(do_size&&!do_depth) {
        read_matrix(p,0x169B0,camera.view);
        read_matrix(p,0x16970,camera.projection);
        camera.offsets[0]=quad(p,0x163B0);camera.offsets[1]=quad(p,0x163C0);
        camera.size_scale=quad(p,0x16800);
        camera.view_ok=camera.projection_ok=0;
#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON)
        if(neon) {
            camera.view_ok=camera.projection_ok=1;
            for(unsigned i=0;i<4;i++) {
                camera.view_ok&=ms_geometry_in_range(ms_geometry_vec(camera.view[i]));
                camera.projection_ok&=ms_geometry_in_range(ms_geometry_vec(camera.projection[i]));
            }
        }
#endif
    }
    if(do_frustum) {
        frustum.origin=quad(p,0x16860);frustum.axis=quad(p,0x16870);
        frustum.cone=quad(p,0x16880);frustum.cap=quad(p,0x16890);
        for(unsigned i=0;i<5;i++)frustum.planes[i]=quad(p,0x168A0+16*i);
#if !TARGET_OS_IPHONE && defined(__aarch64__) && defined(__ARM_NEON)
        if(neon)pack_frustum_planes(&frustum);
#endif
    }
    for(unsigned i=0;i<count;i++) {
        unsigned record=records+20*i,flags=word(p,record+12),type=word(p,record+8);
        if(!(flags&1))continue;
        Vec matrix[4];read_matrix(p,matrices+64*i,matrix);
#if defined(__aarch64__)
        int m_in_range=rtz_ok &&
            ms_geometry_in_range(ms_geometry_vec(matrix[0])) &&
            ms_geometry_in_range(ms_geometry_vec(matrix[1])) &&
            ms_geometry_in_range(ms_geometry_vec(matrix[2])) &&
            ms_geometry_in_range(ms_geometry_vec(matrix[3]));
#else
        int m_in_range=0;
#endif
        Vec sphere=quad(p,spheres+16*i),scale=length3_rtz(matrix[2],rtz_ok);
        Vec world=transform_rtz(matrix,with_w(sphere,0x3f800000),m_in_range);
        world=with_w(world,mul(lane(sphere,3),scale)._u32[0]);
#if defined(__aarch64__)
        int world_ok=rtz_ok && wws_xyz_in_range(world);
#else
        int world_ok=0;
#endif
        Vec radius=mul(scalar(p,record),scale),weight=scalar(p,record+4),depth=zero();int omit_secondary=0;
        store_word(p,record,radius._u32[0]);
        unsigned lod=base_lod;
        if(!mode) {
            Vec z=plane_distance_rtz(lod_plane,world,world_ok);lod=0x10000;
            if(gt(z,zero())) {
                Vec inv=reciprocal(z),estimate=mul(radius,inv);
                Vec size=mul(mul(madd(nms(estimate,z,radius),inv,estimate),scale_c),splat(0x44870000));
                unsigned kind=type&65535;
                if(!gt(size,scalar(p,0x164F0+4*kind)))lod=gt(size,scalar(p,0x164C0+4*kind))?0x20000:0x40000;
            }
        }
        if(!(type&lod)) { increment(p,stats+8);continue; }
        if(do_size) {
            if(!do_depth) {
                if(projected_size_reject(&camera,world,weight,neon)) { increment(p,stats+8);continue; }
            } else {
                depth=plane_distance_rtz(depth_plane,world,world_ok);
                Vec inv=reciprocal(depth),approx=mul(one(),inv);
                inv=madd(nms(approx,depth,one()),inv,approx);
                Vec size=mul(mul(mul(radius,inv),scale_c),splat(0x44870000));
                Vec threshold=scalar(p,0x163F0+4*(type&65535));int reject;
                if(gt(depth,zero())) {
                    Vec relative=mul(lane(world,3),inv);
                    omit_secondary=gt(threshold,size)||gt(quad(p,0x16900),relative);
                    reject=gt(mul(weight,quad(p,0x16910)),relative);
                } else {
                    reject=!gt(depth,negate(lane(world,3)));
                    omit_secondary=reject||gt(threshold,negate(size));
                }
                if(reject) { increment(p,stats+8);continue; }
            }
        }
        /* The old transform only writes private callee scratch. Delay it
         * until a sphere test actually needs the more expensive box test. */
        LazyBox box={.ready=0,.m_in_range=m_in_range,.rtz_ok=rtz_ok,.matrix=matrix,.address=boxes+64*i};
        if(do_frustum&&(frustum_sphere_reject(&frustum,world,neon)||
           box_plane_test(get_corners(&box,p),p,0,frustum.planes,5,0))) { increment(p,stats+4);continue; }
        if(do_occlude&&occluded(p,world,&box,rtz_ok)) { increment(p,stats);continue; }
        increment(p,stats+12);
        unsigned index=base_idx+i;
        if(auxiliary&&(flags>>1)) {
            unsigned n=word(p,0x17AD0);
            if(n<2048) { increment_counter(p,0x17AD0);store_word(p,auxiliary+4*n,index);store_word(p,0x19AE0+4*n,depth._u32[0]); }
            if((flags>>1)==2) { n=increment_counter(p,0x16AB0);store_word(p,0x16AC0+4*n,index); }
        } else {
            unsigned n=increment_counter(p,0x16770);store_word(p,primary+4*n,index);increment(p,stats+16);
        }
        if(secondary&&!omit_secondary) {
            unsigned n=increment_counter(p,0x17AC0);store_word(p,secondary+4*n,index);store_word(p,0x17AE0+4*n,depth._u32[0]);
        }
    }
    return 1;
}

static int chain_enabled(unsigned mask) {
    static atomic_int enabled=-1;
    int active=atomic_load_explicit(&enabled,memory_order_relaxed);
    if(active<0) {
        const char* s=getenv("MOTORSTORM_WWS_CHAIN");active=s&&s[0]>='0'&&s[0]<='7'&&!s[1]?s[0]-'0':0;
        if(getenv("SPU_HOST_DEPTH_MAX")||getenv("SPU_SN_DEFER")||getenv("SPU_PCHIST")||
           getenv("MOTORSTORM_CULL_PROFILE")||getenv("MOTORSTORM_GEOMETRY_CAPTURE"))active=0;
        atomic_store_explicit(&enabled,active,memory_order_relaxed);
    }
    return (active&mask)!=0;
}

int ms_wws_chain_try(spu_context* ctx) {
    if(!chain_enabled(1))return 0;
    WWS_DIAGNOSTIC(static SPU_THREAD_LOCAL uint64_t calls,accepted,objects,guard_rejects,layout_rejects;)
    WWS_DIAGNOSTIC(++calls;)int result=0;
    /* Only the checked caller's void subroutine is replaced. A pending IRQ,
     * diagnostic dispatch or unsupported stack always takes the original.
     * Channel/DMA operations remain outside this arithmetic phase. Runtime
     * steps count host transfers, not guest cycles, and need no emulation. */
    unsigned sp=ctx->gpr[1]._u32[0];
    if(!ms_geometry_safe(ctx)||ctx->status!=SPU_STATUS_RUNNING||ctx->irq_saved||
       sp<0x3B060||sp>SPU_LS_SIZE-336||(sp&15)){ WWS_DIAGNOSTIC(++guard_rejects;) }
    else {
        unsigned ret=word(ctx->ls,sp+320);
        if(ret!=0x9820&&ret!=0xAEF4&&ret!=0xAF98&&ret!=0xB028&&ret!=0xB0A0){ WWS_DIAGNOSTIC(++guard_rejects;) }
        else if((result=ms_wws_classify_batch(ctx->ls,ctx->gpr[83]._u32[0]))) {
            WWS_DIAGNOSTIC(++accepted;objects+=ctx->gpr[83]._u32[0];)
        } else { WWS_DIAGNOSTIC(++layout_rejects;) }
    }
#if PS3_PASSIVE_METRICS
    if(calls==1||!(calls&8191))fprintf(stderr,
        "[wws-chain] calls=%llu accepted=%llu objects=%llu guard=%llu layout=%llu\n",
        (unsigned long long)calls,(unsigned long long)accepted,(unsigned long long)objects,
        (unsigned long long)guard_rejects,(unsigned long long)layout_rejects);
#endif
    return result;
}

/* Equal-key partition order is observable: the following occlusion pass keeps
 * only a bounded prefix. This is the original Dinkumware-style algorithm, not
 * a replacement with libc qsort (whose tie order differs).
 *
 * The partition/median algorithm is adapted from Microsoft STL's algorithm:
 * Copyright (c) Microsoft Corporation.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 * https://github.com/microsoft/STL/blob/main/stl/inc/algorithm
 * See wws_sort.LICENSE.txt. Modified here for C, fixed-capacity SPU records,
 * exact extended-float ordering and transactional fallback before LS writes.
 */
typedef struct SortItem { uint32_t index; int32_t key; } SortItem;
static void sort_swap(SortItem* a,SortItem* b) { SortItem t=*a;*a=*b;*b=t; }
static void sort_med3(SortItem* a,SortItem* b,SortItem* c) {
    if(b->key>a->key)sort_swap(a,b);
    if(c->key>b->key) {sort_swap(b,c);if(b->key>a->key)sort_swap(a,b);}
}
static int sort_range(SortItem* a,unsigned lo,unsigned hi,unsigned ideal) {
    while(hi-lo>32) {
        if(!ideal)return 0; /* Original heap path, with no partial publication. */
        unsigned mid=lo+(hi-lo)/2,last=hi-1;
        if(last-lo>40) {
            unsigned step=(hi-lo)/8;
            sort_med3(a+lo,a+lo+step,a+lo+2*step);
            sort_med3(a+mid-step,a+mid,a+mid+step);
            sort_med3(a+last-2*step,a+last-step,a+last);
            sort_med3(a+lo+step,a+mid,a+last-step);
        } else sort_med3(a+lo,a+mid,a+last);
        unsigned pf=mid,pl=mid+1;
        while(lo<pf&&a[pf-1].key==a[pf].key)--pf;
        while(pl<hi&&a[pl].key==a[pf].key)++pl;
        unsigned gf=pl,gl=pf;
        for(;;) {
            for(;gf<hi;++gf) {
                if(a[pf].key>a[gf].key)continue;
                if(a[gf].key>a[pf].key)break;
                if(pl!=gf)sort_swap(a+pl++,a+gf);else ++pl;
            }
            for(;lo<gl;--gl) {
                if(a[gl-1].key>a[pf].key)continue;
                if(a[pf].key>a[gl-1].key)break;
                if(--pf!=gl-1)sort_swap(a+pf,a+gl-1);
            }
            if(gl==lo&&gf==hi)break;
            if(gl==lo) {
                if(pl!=gf)sort_swap(a+pf,a+pl);
                ++pl;sort_swap(a+pf,a+gf);++pf;++gf;
            } else if(gf==hi) {
                if(--gl!=--pf)sort_swap(a+gl,a+pf);
                sort_swap(a+pf,a+--pl);
            } else {sort_swap(a+gf,a+--gl);++gf;}
        }
        ideal=ideal/2+ideal/4;
        if(pf-lo<hi-pl) {if(!sort_range(a,lo,pf,ideal))return 0;lo=pl;}
        else {if(!sort_range(a,pl,hi,ideal))return 0;hi=pf;}
    }
    for(unsigned i=lo+1;i<hi;i++) {
        SortItem value=a[i];unsigned j=i;
        while(j>lo&&value.key>a[j-1].key) {a[j]=a[j-1];--j;}
        a[j]=value;
    }
    return 1;
}
int ms_wws_sort_occluders(uint8_t* p,unsigned count) {
    if(count>144)return 0;
    SortItem a[144];
    for(unsigned i=0;i<count;i++) {
        unsigned index=word(p,0x26CC0+4*i);if(index>=144)return 0;
        uint32_t bits=word(p,0x26A80+4*index);
        /* SPU compares exponent-255 values as finite and flushes exponent-zero
         * values to signed zero. The monotonic signed key matches both. */
        int32_t mag=(bits&0x7f800000)?(int32_t)(bits&0x7fffffff):0;
        a[i]=(SortItem){index,(bits&0x80000000)?-mag:mag};
    }
    if(!sort_range(a,0,count,count))return 0;
    for(unsigned i=0;i<count;i++)store_word(p,0x26CC0+4*i,a[i].index);
    return 1;
}

static int select_layout(const uint8_t* p,unsigned count) {
    unsigned spheres=word(p,0x16A90);
    if(count>144||spheres<0x27000||spheres>0x3B000-144*16||(spheres&15))return 0;
    const uint32_t shuffle[4]={0x00010203,0x04050607,0x08090a0b,0x10111213};
    for(unsigned i=0;i<4;i++)if(word(p,0x16370+4*i)!=shuffle[i])return 0;
    for(unsigned i=0;i<count;i++) {
        unsigned index=word(p,0x26CC0+4*i);
        if(index>=144||word(p,0x1BAE0+304*index+288)>18)return 0;
    }
    return 1;
}
/* Structure-of-arrays SIMD: a lane is one sphere, rather than an unused
 * rotation of the same dot product. All operations still use exact SPU RTZ
 * helpers, so extended inputs need no approximation or range assumption. */
static Vec frustum_spheres4(const uint8_t* p,Vec x,Vec y,Vec z,Vec radius) {
    Vec axis=quad(p,0x16870),origin=quad(p,0x16860),cone=quad(p,0x16880);
    Vec ax=lane(axis,0),ay=lane(axis,1),az=lane(axis,2),cap=mul(radius,scalar(p,0x16890));
    Vec ox=sub(x,nms(ax,cap,lane(origin,0))),oy=sub(y,nms(ay,cap,lane(origin,1)));
    Vec oz=sub(z,nms(az,cap,lane(origin,2)));
    Vec projection=madd(az,oz,madd(ay,oy,mul(ax,ox)));
    Vec distance=madd(oz,oz,madd(oy,oy,mul(ox,ox)));
    Vec rejected=spu_nor(spu_fcgt(projection,zero()),spu_fcgt(projection,zero()));
    rejected=spu_or(rejected,spu_fcgt(mul(mul(lane(cone,2),lane(cone,2)),distance),mul(projection,projection)));
    if(spu__nv_all4(ms_geometry_vec(rejected)))return rejected;
    ox=sub(x,lane(origin,0));oy=sub(y,lane(origin,1));oz=sub(z,lane(origin,2));
    projection=negate(madd(az,oz,madd(ay,oy,mul(ax,ox))));
    distance=madd(oz,oz,madd(oy,oy,mul(ox,ox)));
    Vec back=spu_andc(spu_fcgt(projection,zero()),
        spu_fcgt(mul(mul(lane(cone,3),lane(cone,3)),distance),mul(projection,projection)));
    rejected=spu_or(rejected,spu_and(back,spu_fcgt(distance,mul(radius,radius))));
    for(unsigned j=0;j<5;j++) {
        Vec plane=quad(p,0x168A0+16*j);
        Vec d=add(madd(lane(plane,2),z,madd(lane(plane,1),y,mul(lane(plane,0),x))),lane(plane,3));
        Vec inside=spu_fcgt(zero(),sub(d,radius));rejected=spu_or(rejected,spu_nor(inside,inside));
        if(spu__nv_all4(ms_geometry_vec(rejected)))break;
    }
    return rejected;
}
int ms_wws_select_occluders(uint8_t* p,unsigned count,unsigned* selected) {
    if(!select_layout(p,count))return 0;
    unsigned n=0,spheres=word(p,0x16A90);uint32_t indices[144];
    for(unsigned i=0;i<count;i+=4) {
        unsigned ids[4],lanes=count-i<4?count-i:4;
        Vec x=zero(),y=zero(),z=zero(),radius=zero();
        for(unsigned k=0;k<lanes;k++) {
            ids[k]=word(p,0x26CC0+4*(i+k));Vec sphere=quad(p,spheres+16*ids[k]);
            x._u32[k]=sphere._u32[0];y._u32[k]=sphere._u32[1];z._u32[k]=sphere._u32[2];radius._u32[k]=sphere._u32[3];
        }
        Vec rejected=frustum_spheres4(p,x,y,z,radius);
        for(unsigned k=0;k<lanes;k++)if(!rejected._u32[k])indices[n++]=ids[k];
    }
    /* F044..F2E8 performs pairwise plane tests but has no memory/channel writes
     * and no live result. The source audit proves its only output registers
     * die in F2F8..F530; no inferred visual approximation is involved. */
    for(unsigned i=0;i<n;i++) {
        store_word(p,0x26840+4*i,indices[i]);store_word(p,0x265F0+4*i,indices[i]);
    }
    store_quad(p,0x26830,splat(n));*selected=n;return 1;
}
int ms_wws_sort_try(spu_context* ctx) {
    if(!chain_enabled(2))return 0;
    WWS_DIAGNOSTIC(static SPU_THREAD_LOCAL uint64_t calls,accepted,objects,guard_rejects,layout_rejects,selected_batches;)
    WWS_DIAGNOSTIC(++calls;)int result=0;unsigned n=ctx->gpr[18]._u32[0],sp=ctx->gpr[1]._u32[0];
    if(!ms_geometry_safe(ctx)||ctx->status!=SPU_STATUS_RUNNING||ctx->irq_saved||
       sp<0x3B200||sp>SPU_LS_SIZE-32||(sp&15)||ctx->gpr[87]._u32[0]!=0x26CC0||
       word(ctx->ls,0x16AA0)!=n){ WWS_DIAGNOSTIC(++guard_rejects;) }
    else if((result=ms_wws_sort_occluders(ctx->ls,n))) {
        ctx->gpr[87]=spu_ila(0x26CC0);WWS_DIAGNOSTIC(++accepted;objects+=n;)
        unsigned selected;
        if(chain_enabled(4)&&ms_wws_select_occluders(ctx->ls,n,&selected)) {
            ctx->gpr[10]=spu_il((int)selected);result=2;WWS_DIAGNOSTIC(++selected_batches;)
        }
    } else { WWS_DIAGNOSTIC(++layout_rejects;) }
#if PS3_PASSIVE_METRICS
    if(calls==1||!(calls&8191))fprintf(stderr,
        "[wws-sort] calls=%llu accepted=%llu objects=%llu guard=%llu layout=%llu selected=%llu\n",
        (unsigned long long)calls,(unsigned long long)accepted,(unsigned long long)objects,
        (unsigned long long)guard_rejects,(unsigned long long)layout_rejects,(unsigned long long)selected_batches);
#endif
    return result;
}
