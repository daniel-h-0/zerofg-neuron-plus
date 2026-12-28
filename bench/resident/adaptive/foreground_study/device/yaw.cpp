#include <cassert>
#include "motion.hpp"
#define main ignored_check_foreground
#include "check_foreground.cpp"
#undef main
int main(int argc,char** argv){
    assert(argc==2);
    witness::Frames t(H);
    const float a=-28.f*W/1920.f,b=-36.f*W/1920.f;
    auto f=gzopen(argv[1],"wb1");assert(f);
    for(int k=0;k<3;k++){
        float phase=k*.5f;
        render_scene(t.a.data(),phase,a,b,false,t.x0,t.x1,t.y0,t.y1,0,0,k-1);
        assert(gzwrite(f,t.a.data(),bytes)==bytes);
        render_scene(t.a.data(),phase,a,b,true,t.x0,t.x1,t.y0,t.y1,0,0,k-1);
        int n=4*(t.x1-t.x0);
        for(int y=t.y0;y<t.y1;y++)assert(gzwrite(f,t.a.data()+4*(y*W+t.x0),n)==n);
    }
    assert(gzclose(f)==Z_OK);
    witness::Yaw loaded(argv[1],t);
    for(int dx:{0,-2,4,6,8,14}){
        loaded.draw(t,dx);
        std::vector<uint8_t> ref(bytes);
        for(int k=0;k<3;k++){
            render_scene(ref.data(),k*.5f,a,b,true,t.x0,t.x1,t.y0,t.y1,float(dx),0,k-1);
            assert(ref==(k==0?t.a:k==1?t.truth:t.b));
        }
    }
    printf("%dx%d synthetic yaw endpoint and target identity passed\n",W,H);
}
