// Reuse the measured color and geometry controls. The post pass filters each
// phase independently. Never pass owner maps or withheld frames into FG.
#define picture unfiltered_picture
#define cases unfiltered_cases
#include "scenes.h"
#undef cases
#undef picture

enum class Filter { Raw, Half, Blur, Sharp };
Filter identify(std::string name) {
    if(name.starts_with("raw."))return Filter::Raw;
    if(name.starts_with("half."))return Filter::Half;
    if(name.starts_with("box."))return Filter::Blur;
    MUST(name.starts_with("contrast."));
    return Filter::Sharp;
}

std::vector<Case> cases(){
    std::vector<Case> result;
    for(std::string prefix:{"raw.","half.","box.","contrast."}) {
        for(auto item:unfiltered_cases()) {
            if(item.matched()) {
                if(item.name!="town_clean" && item.name!="town_slats" && item.name!="forest_slats")
                    continue;
            } else {
                if(item.factor!=4 || prefix=="raw.")continue;
                if(prefix=="half." && item.name!="reed" && item.name!="cross-ink" &&
                        item.name!="soft")continue;
            }
            item.name=prefix+item.name;
            result.push_back(item);
        }
    }
    return result;
}

template <Filter filter>
Frame transform(const Frame& in){
    auto output=Frame(PIX);
    for(int y=0;y<int(H);++y) {
        const uint32_t* row=&in[y*W];
        const uint32_t* prev=&in[((y+H-1)%H)*W];
        const uint32_t* next=&in[((y+1)%H)*W];
        for(int x=0;x<int(W);++x) {
            int l=x==0?int(W)-1:x-1;
            int r=x==int(W)-1?0:x+1;
            auto value=[&](int k) {
                const int c=channel(row[x],k);
                if constexpr(filter==Filter::Half)
                    return (c+channel(row[r],k)+channel(next[x],k)+channel(next[r],k)+2)/4;
                const int cross=channel(row[l],k)+channel(row[r],k)+
                                channel(prev[x],k)+channel(next[x],k);
                if constexpr(filter==Filter::Sharp)
                    return std::clamp((c*8-cross+2)/4,0,255);
                const int diagonal=channel(prev[l],k)+channel(prev[r],k)+
                                   channel(next[l],k)+channel(next[r],k);
                return (c*4+cross*2+diagonal+8)/16;
            };
            output[y*W+x]=rgb(value(0),value(1),value(2));
        }
    }
    return output;
}

Image picture(Case item,int phase){
    const auto filter=identify(item.name);
    item.name.erase(0,item.name.find('.')+1);
    auto sample=unfiltered_picture(item,phase);
    switch(filter) {
    case Filter::Raw: break;
    case Filter::Half: sample.pixel=transform<Filter::Half>(sample.pixel);break;
    case Filter::Blur: sample.pixel=transform<Filter::Blur>(sample.pixel);break;
    case Filter::Sharp: sample.pixel=transform<Filter::Sharp>(sample.pixel);break;
    }
    return sample;
}
