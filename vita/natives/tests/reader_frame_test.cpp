// A captured state's whole last frame (its complete display list) through the GE reader, three times over: a hash of
// every draw it hands over (every byte of its state but padding and pointers, bones, indices, versions, where its
// vertices are). reader_frame_test.sh builds it against two versions of the reader and compares. Lists in video
// memory (not in a state) are stood in by a RET. The state holds game RAM: kept local.
#include "gpu/ge_state.hpp"
#include "perf/frame_stats.hpp"
#include "profile.hpp"
#include "psprecomp/guest_memory.hpp"
#include <cstdio>
#include <cstring>
#include <chrono>
#include <vector>
namespace portablekit { const char *env(const char *) { return nullptr; }
namespace perf { bool alternate_off(NewPath) { return false; } bool split_enabled() noexcept { return false; }
std::uint64_t split_ticks() noexcept { return 0u; } void add_split(Split, std::uint64_t) noexcept {} } }
using namespace portablekit::gpu;
std::uint64_t sum=0; unsigned draws=0; std::uint64_t H=1;
[[gnu::noinline]] void frame(GeState&g,const psprecomp::GuestMemory&m,std::uint32_t pc){bool f=false; g.execute(m,pc,0u,f);}
int main(int c,char**v){ static psprecomp::GuestMemory m(64u<<20); std::FILE*f=std::fopen(v[1],"rb"); std::fseek(f,876,0); (void)!std::fread(m.raw_pointer(0x08000000u,64u<<20),1,64u<<20,f);
 std::uint32_t cur=m.load32(0x09AF6A30u)&0x1fffffffu, start=cur==0x09844B80u?0x0989D000u:0x09844B80u;
 for(std::uint32_t a=0x04000000u;a<0x04200000u;a+=4u) m.store32(a,0x0B000000u);
 unsigned runs=0; { auto*w=reinterpret_cast<std::uint32_t*>(m.raw_pointer(0x08000000u,64u<<20)); for(std::size_t i=0;i+13<(16u<<20);++i){ if((w[i]>>24)!=0x2B) continue; bool ok=(w[i+12]>>24)==0x0B; for(int k=0;k<12&&ok;++k) ok=(w[i+k]>>24)==0x2B; if(!ok) continue; unsigned char b[36]; for(int k=0;k<12;++k){b[3*k]=w[i+k];b[3*k+1]=w[i+k]>>8;b[3*k+2]=w[i+k]>>16;} w[i]=0xA70000u; std::memcpy(&w[i+1],b,36); w[i+10]=w[i+11]=0; ++runs; i+=12; } }
 std::printf("%u runs\n",runs); GeState g; g.set_raw_vertices(true); g.set_version_by_change(true); set_merge_draws(true);
 g.set_draw_sink([](DrawCall&d){sum+=d.state_version; ++draws; { static unsigned char b[sizeof(DrawCall)]; std::memcpy(b,&d,sizeof d); auto z=[&](auto&f){std::memset(b+((unsigned char*)&f-(unsigned char*)&d),0,sizeof f);}; z(d.vertices);z(d.indices);z(d.raw_vertices);z(d.bone_matrices); for(int k:{173,174,175,198,199,209,210,211,225,226,227,649,650,651}) b[k]=0; for(std::size_t k=0;k<sizeof d;++k) H=H*1099511628211ull^b[k]; for(auto i:d.indices) H=H*1099511628211ull^i; for(auto&v:d.vertices) for(std::size_t k=0;k<sizeof(v.position)+0;++k) H=H*1099511628211ull^((unsigned char*)&v.position)[k]; } H=H*1099511628211ull^(d.vertex_address*31u+d.raw_count+d.indices.size()*7u+(unsigned)d.primitive); for(float x:d.world){std::uint32_t q;std::memcpy(&q,&x,4);H=H*1099511628211ull^q;} H=H*1099511628211ull^d.material_color^d.texture_map; if(d.bone_matrices) for(int k=0;k<96;++k){std::uint32_t q;std::memcpy(&q,d.bone_matrices+k,4);H=H*1099511628211ull^q;} H=H*1099511628211ull^d.state_version^(d.program_version<<20);});
 int n=c>2?atoi(v[2]):3; for(int i=0;i<n;++i) frame(g,m,start);
 std::printf("hash %016llx %u draws a frame\n",(unsigned long long)H,draws/n); }
