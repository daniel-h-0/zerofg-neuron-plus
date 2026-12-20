// c++ -std=c++17 -O2 native_tests/pair_check_test.cpp && ./a.out
#include "../suite/pair_check.hpp"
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
int main(){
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
