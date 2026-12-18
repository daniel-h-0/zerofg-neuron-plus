// c++ -std=c++17 -O2 native_tests/pair_check_test.cpp && ./a.out
#include "../suite/pair_check.hpp"
#include <cassert>
#include <cstdio>

using namespace zero_check;
using Bytes=std::vector<uint8_t>;
static_assert(sampleCount==13299, "Update the Android receipt when changing sample geometry");

static Bytes frame(int w,int a,int b){
    Bytes data(width*height*4);
    int shift=(a+b)*width/(2*w);
    visit([&](int i,int x,int y){
        int delta=(i%5)-2;
        data[4*i+1]=uint8_t(luma((x+shift)*w/width,y*w/width)+delta);
        data[4*i+3]=255;
    });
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
    for(int w:{960,1280})for(int k=0;k<6;k++){
        Midpoint mid;
        const int a=phase(k), b=phase(k+1);
        auto correct=frame(w,a,b);
        assert(mid.observe(correct.data(),k,w) && mid.count==sampleCount);
        assert(!mid.observe(frame(w,a,a).data(),k,w));
        assert(!mid.observe(frame(w,b,b).data(),k,w));
        assert(!mid.observe(frame(w,phase(k+2),phase(k+3)).data(),k,w));
        auto damaged=correct;
        mark(damaged.data());
        assert(!mid.observe(damaged.data(),k,w) && mid.untouched==sampleCount);
        const int i=border*width+border;
        std::copy_n(damaged.data()+4*i,4,correct.data()+4*i);
        assert(!mid.observe(correct.data(),k,w) && mid.untouched==1);
        std::fill(damaged.begin(),damaged.end(),255);
        assert(!mid.observe(damaged.data(),k,w));
    }
    puts("PASS paired residual and midpoint checks including stale slots, endpoint copies and partial writes");
}
