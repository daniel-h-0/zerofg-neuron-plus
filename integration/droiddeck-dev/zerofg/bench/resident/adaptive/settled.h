#pragma once

namespace zr::adaptive {
// Every step of a camera fit measures the pair on another sparse grid.
// Once the camera is right the next grid still asks for a change of a
// pixel or so in some direction, and the following one takes it back.
// Such steps never get smaller. They cost as much as the first ones and
// leave the camera at whatever the last grid happened to say.
//
// Compare how far the last few steps got with how long they were. Steps
// that add up to less than half of their length wander about the answer.
// Their mean is a better estimate than any one of them. Give every
// parameter in pixels at the edge of the image.
template<int N>
struct Settled {
    static constexpr int window=4;
    float seen[window+1][N];
    int n=0;
    void reset(){n=0;}
    bool add(const float* p){
        for(int i=0;i<N;i++)seen[n%(window+1)][i]=p[i];
        if(++n<=window)return false;
        float length=0,gain=0;
        for(int i=0;i<N;i++){
            for(int k=1;k<=window;k++)length+=size(at(k)[i]-at(k-1)[i]);
            gain+=size(at(window)[i]-at(0)[i]);
        }
        return 2*gain<length;
    }
    // The oldest entry only marks where the window began.
    void mean(float* p)const{
        for(int i=0;i<N;i++){
            float sum=0;
            for(int k=1;k<=window;k++)sum+=at(k)[i];
            p[i]=sum*(1.f/window);
        }
    }
private:
    static float size(float v){return v<0?-v:v;}
    const float* at(int k)const{return seen[(n+k)%(window+1)];}
};
} // namespace zr::adaptive
