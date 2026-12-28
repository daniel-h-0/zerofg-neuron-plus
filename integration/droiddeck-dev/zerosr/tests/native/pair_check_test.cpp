// c++ -std=c++17 -O2 tests/native/pair_check_test.cpp && ./a.out
#include "../../suite/pair_check.hpp"
#include <cassert>
#include <cstdio>

using namespace zero_check;
using Bytes=std::vector<uint8_t>;
static_assert(sampleCount==13299, "Update the Android receipt when changing sample geometry");

static Bytes frame(int w,int a,int b,int output=width){
    Bytes data(output*(output*9/16)*4);
    int shift=(a+b)*output/(2*w);
    visit([&](int i,int x,int y){
        int delta=(i%5)-2;
        data[4*i+1]=uint8_t(luma((x+shift)*w/output,y*w/output)+delta);
        data[4*i+3]=255;
    },output);
    return data;
}
static void testFeatures(){
    using F=Features;
    static_assert(F::w==1440 && F::h==810 && width==1920 && height==1080);
    static_assert(F::samples==4608 && F::bytes==9331200 && F::runs==6);
    Bytes input(F::w*F::h),raw(F::bytes),last(F::bytes);
    F probe;
    for(int frame=-1;frame<F::runs;frame++){
        F::fill(input.data(),frame);
        // A synthetic NHWC response with lane offsets and 1 LSB noise.
        for(int i=0;i<F::w*F::h;i++)for(int c=0;c<F::channels;c++)
            raw[i*8+c]=uint8_t(input[i]/2+3*c+((i+c+frame+1)%3)-1);
        if(frame>=0){
            F stale=probe;
            assert(!stale.observe(last.data(),frame));
        }
        if(frame==1){
            // Bottom-right stays textured. A stale row there looks plausible.
            Bytes stale=raw;
            std::copy_n(last.end()-8*8,8*8,stale.end()-8*8);
            F test=probe;
            assert(!test.observe(stale.data(),frame));
        }
        if(frame==0){
            auto rejected=[&](const Bytes& bad){
                F test=probe;
                assert(!test.observe(bad.data(),frame));
            };
            // The left third must stay quiet, and both far edges must retire.
            Bytes bad=raw;
            std::copy_n(raw.data()+8*(F::w-8),8*8,bad.data());
            rejected(bad);
            bad=raw;
            std::copy_n(last.end()-F::w*8,F::w*8,bad.end()-F::w*8);
            rejected(bad);
            bad=raw;
            std::fill(bad.end()-8*8,bad.end(),0);
            rejected(bad);
            bad=raw;
            for(int i=F::w-1;i<F::w*F::h;i+=F::w)
                std::copy_n(last.data()+8*i,8,bad.data()+8*i);
            rejected(bad);
            bad=raw;
            for(int y=F::h/2-4;y<F::h/2+4;y++){
                int offset=8*(y*F::w+F::w/2-4);
                std::copy_n(last.data()+offset,8*8,bad.data()+offset);
            }
            rejected(bad);
            bad=last;
            for(int i=0;i<F::bytes;i+=8)bad[i]=raw[i];
            rejected(bad);
        }
        assert(probe.observe(raw.data(),frame));
        raw.swap(last);
    }
}
static void testKnots(){
    using K=Knots;
    static_assert(K::samples==2304 && K::bytes==4187820 && K::runs==6);
    Bytes input(K::w*K::h),raw(K::bytes,128);
    K probe;
    for(int frame=-1;frame<K::runs;frame++){
        K::fill(input.data(),frame);
        if(frame>=0){
            K stale=probe;
            assert(!stale.observe(raw.data(),frame));
        }
        for(int i=0;i<K::w*K::h;i++)for(int c=0;c<K::channels;c++)
            raw[i*K::channels+c]=input[i]==128?128:uint8_t(input[i]+c);
        if(frame==-1){
            Bytes empty(K::bytes,0);
            K blank;
            assert(!blank.observe(empty.data(),frame));
        }
        assert(probe.observe(raw.data(),frame));
    }
}
int main(){
    testFeatures();
    testKnots();
    Residual sr;
    Bytes data(width*height,128);
    assert(!sr.observe(data.data(),true));
    std::fill(data.begin(),data.end(),0);
    assert(!sr.observe(data.data(),true));
    visit([&](int i,int x,int y){ data[i]=uint8_t(128+((x+y)%5)); });
    assert(sr.observe(data.data(),true) && sr.count==sampleCount);
    assert(!sr.observe(data.data()));
    data[border*width+border]=133;
    assert(!sr.observe(data.data()));
    visit([&](int i,int,int){ data[i]=uint8_t(data[i]-3); });
    assert(sr.observe(data.data()));
    static_assert(samples(1280)==5640);
    for(int output:{1280,1920})for(int w:{960,1280,1920})for(int k=0;k<6;k++){
        if(output==1280 && w!=output)continue;
        Midpoint mid;
        const int a=phase(k), b=phase(k+1);
        auto correct=frame(w,a,b,output);
        assert(mid.observe(correct.data(),k,w,output) && mid.count==samples(output));
        assert(!mid.observe(frame(w,a,a,output).data(),k,w,output));
        assert(!mid.observe(frame(w,b,b,output).data(),k,w,output));
        assert(!mid.observe(frame(w,phase(k+2),phase(k+3),output).data(),k,w,output));
        auto damaged=correct;
        mark(damaged.data(),output);
        assert(!mid.observe(damaged.data(),k,w,output) && mid.untouched==samples(output));
        const int i=border*output+border;
        std::copy_n(damaged.data()+4*i,4,correct.data()+4*i);
        assert(!mid.observe(correct.data(),k,w,output) && mid.untouched==1);
        std::fill(damaged.begin(),damaged.end(),255);
        assert(!mid.observe(damaged.data(),k,w,output));
    }
    puts("PASS paired residual and midpoint checks including stale slots, endpoint copies and partial writes");
}
